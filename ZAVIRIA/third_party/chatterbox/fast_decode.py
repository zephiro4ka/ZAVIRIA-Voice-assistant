"""Быстрый цикл генерации T3 (Chatterbox Multilingual) с теми же вычислениями в fp32.

Вместо T3.inference из chatterbox-tts 0.1.7:
- KV-кэш фиксированного размера (StaticCache) — без перевыделения памяти на каждом шаге;
- шаг декодера записан в CUDA Graph и прогоняется одним вызовом (на видеокарте);
- веса внимания для AlignmentStreamAnalyzer считаются только для 3 нужных голов;
- выборка токена (CFG, штраф повторов, min_p, top_p, температура) — ровно как в оригинале.

Подключение: fast_decode.install() до загрузки модели — подменяет T3.inference.
`rep_limit` — сколько одинаковых токенов подряд считать зацикливанием (в оригинале 2).
"""
import copy
import torch
import torch.nn.functional as F

GRAPH = True       # на cuda — CUDA Graph; на cpu просто статический кэш
rep_limit = 2      # как в chatterbox 0.1.7
_installed = False


def _spy_attention(module, query, key, value, attention_mask, dropout=0.0, scaling=None, **kw):
    from transformers.integrations.sdpa_attention import sdpa_attention_forward
    out, _ = sdpa_attention_forward(module, query, key, value, attention_mask,
                                    dropout=dropout, scaling=scaling, **kw)
    h = module._zav_head
    kvh = h // module.num_key_value_groups
    w = torch.matmul(query[:1, h], key[:1, kvh].transpose(-1, -2)) * (scaling if scaling is not None else module.scaling)
    if attention_mask is not None:
        m = attention_mask[:1, 0, :, : w.shape[-1]]
        w = w.masked_fill(~m, float("-inf")) if m.dtype == torch.bool else w + m
    elif w.shape[-2] > 1:
        T, S = w.shape[-2:]
        w = w.masked_fill(~torch.ones(T, S, dtype=torch.bool, device=w.device).tril(S - T), float("-inf"))
    module._zav_last = F.softmax(w, dim=-1, dtype=torch.float32)  # (1, T, S)
    return out, None


def _prepare_spies(tfmr, heads):
    from transformers.modeling_utils import ALL_ATTENTION_FUNCTIONS
    ALL_ATTENTION_FUNCTIONS["zav_spy"] = _spy_attention
    spies = []
    for layer_idx, head_idx in heads:
        attn = tfmr.layers[layer_idx].self_attn
        if getattr(attn, "_zav_head", None) is None:
            attn.config = copy.copy(attn.config)
            attn.config._attn_implementation = "zav_spy"
            attn._zav_head = head_idx
        spies.append(attn)
    if tfmr.config._attn_implementation == "eager":
        tfmr.config._attn_implementation = "sdpa"
    tfmr.config.output_attentions = False
    return spies


class _Decoder:
    """Один шаг декодера: эмбеддинг токена → логиты, через статический кэш."""

    def __init__(self, t3, max_len, device):
        from transformers.cache_utils import StaticCache
        self.t3, self.tf, self.dev, self.L = t3, t3.tfmr, device, max_len
        self.cache = StaticCache(config=self.tf.config, max_cache_len=max_len)
        self.mask = torch.zeros(2, 1, 1, max_len, dtype=torch.bool, device=device)
        self.emb = torch.zeros(2, 1, t3.dim, device=device)
        self.pos = torch.zeros(1, dtype=torch.long, device=device)
        self.graph = None
        self.spies, self.spy_t = [], []

    def _layers(self, h, mask, cache_position):
        pid = cache_position.unsqueeze(0)
        pe = self.tf.rotary_emb(h, position_ids=pid)
        for layer in self.tf.layers[: self.tf.config.num_hidden_layers]:
            h = layer(h, attention_mask=mask, position_embeddings=pe, position_ids=pid,
                      past_key_values=self.cache, use_cache=True, cache_position=cache_position)
        return self.t3.speech_head(self.tf.norm(h))

    def prefill(self, embeds):
        T = embeds.shape[1]
        m = torch.zeros(2, 1, T, self.L, dtype=torch.bool, device=self.dev)
        m[:, :, :, :T] = torch.ones(T, T, dtype=torch.bool, device=self.dev).tril()
        return self._layers(embeds, m, torch.arange(T, device=self.dev))

    def _step(self):
        self.out = self._layers(self.emb, self.mask, self.pos)
        return self.out

    def step(self, emb, pos):
        self.emb.copy_(emb)
        self.pos.fill_(pos)
        self.mask[..., pos] = True
        if self.dev.type != "cuda" or not GRAPH:
            return self._step()
        if self.graph is None:
            s = torch.cuda.Stream(); s.wait_stream(torch.cuda.current_stream())
            with torch.cuda.stream(s):  # прогрев перед записью графа — тем же шагом
                self._step()
            torch.cuda.current_stream().wait_stream(s)
            # прогрев уже записал этот шаг в кэш; запись графа перезапишет то же место тем же
            self.graph = torch.cuda.CUDAGraph()
            with torch.cuda.graph(self.graph):
                self._step()
            # веса голов, которые граф обновляет при каждом повторе (prefill следующей фразы
            # подменяет _zav_last своими тензорами — после повтора возвращаем графовые)
            self.spy_t = [a._zav_last for a in self.spies]
        self.graph.replay()
        for a, t in zip(self.spies, self.spy_t):
            a._zav_last = t
        return self.out


@torch.inference_mode()
def inference(self, *, t3_cond, text_tokens, initial_speech_tokens=None, prepend_prompt_speech_tokens=None,
              num_return_sequences=1, max_new_tokens=None, stop_on_eos=True, do_sample=True,
              temperature=0.8, top_p=0.95, min_p=0.05, length_penalty=1.0, repetition_penalty=1.2, cfg_weight=0.5):
    from chatterbox.models.t3.inference.alignment_stream_analyzer import AlignmentStreamAnalyzer, LLAMA_ALIGNED_HEADS
    from transformers.generation.logits_process import TopPLogitsWarper, MinPLogitsWarper, RepetitionPenaltyLogitsProcessor
    from chatterbox.models.t3.t3 import _ensure_BOT_EOT

    _ensure_BOT_EOT(text_tokens, self.hp)
    text_tokens = torch.atleast_2d(text_tokens).to(dtype=torch.long, device=self.device)
    max_new_tokens = max_new_tokens or self.hp.max_speech_tokens
    init = self.hp.start_speech_token * torch.ones_like(text_tokens[:, :1])
    embeds, len_cond = self.prepare_input_embeds(t3_cond=t3_cond, text_tokens=text_tokens,
                                                 speech_tokens=init, cfg_weight=cfg_weight)
    spies = _prepare_spies(self.tfmr, LLAMA_ALIGNED_HEADS)

    # анализатор без своих перехватчиков: веса голов кладём ему сами
    analyzer = AlignmentStreamAnalyzer.__new__(AlignmentStreamAnalyzer)
    i0, j0 = len_cond, len_cond + text_tokens.size(-1)
    analyzer.text_tokens_slice = (i0, j0); analyzer.eos_idx = self.hp.stop_speech_token
    analyzer.alignment = torch.zeros(0, j0 - i0); analyzer.curr_frame_pos = 0; analyzer.text_position = 0
    analyzer.started = False; analyzer.started_at = None; analyzer.complete = False; analyzer.completed_at = None
    analyzer.generated_tokens = []
    analyzer.last_aligned_attns = [None] * len(spies)

    dev = embeds.device
    bos = torch.tensor([[self.hp.start_speech_token]], dtype=torch.long, device=dev)
    bos_embed = self.speech_emb(bos) + self.speech_pos_emb.get_fixed_embedding(0)
    inputs = torch.cat([embeds, torch.cat([bos_embed, bos_embed])], dim=1)
    T0 = inputs.shape[1]

    dec = getattr(self, "_zav_dec", None)
    if dec is None or dec.L < T0 + max_new_tokens + 1:
        dec = _Decoder(self, T0 + max_new_tokens + 64, dev)
        self._zav_dec = dec
    else:
        dec.cache.reset(); dec.mask.zero_()
    dec.mask[..., :T0] = True
    dec.spies = spies

    logits_all = dec.prefill(inputs)
    def read_attn(length):
        for k, a in enumerate(spies):
            analyzer.last_aligned_attns[k] = a._zav_last[0, :, :length].cpu()
    read_attn(T0)

    generated = bos.clone()
    predicted = []
    top_p_w, min_p_w = TopPLogitsWarper(top_p=top_p), MinPLogitsWarper(min_p=min_p)
    rep = RepetitionPenaltyLogitsProcessor(penalty=float(repetition_penalty))
    logits_step = logits_all[:, -1, :]
    for i in range(max_new_tokens):
        cond, uncond = logits_step[0:1, :], logits_step[1:2, :]
        logits = cond + torch.as_tensor(cfg_weight, device=dev, dtype=cond.dtype) * (cond - uncond)
        logits = _analyzer_step(analyzer, logits, generated[0, -1].item())
        ids = generated[:1, ...]
        logits = rep(ids, logits)
        if temperature != 1.0:
            logits = logits / temperature
        logits = top_p_w(ids, min_p_w(ids, logits))
        next_token = torch.multinomial(torch.softmax(logits, dim=-1), num_samples=1)
        predicted.append(next_token)
        generated = torch.cat([generated, next_token], dim=1)
        if next_token.view(-1) == self.hp.stop_speech_token:
            break
        emb = self.speech_emb(next_token) + self.speech_pos_emb.get_fixed_embedding(i + 1)
        logits_step = dec.step(torch.cat([emb, emb]), T0 + i)[:, -1, :]
        read_attn(T0 + i + 1)
    return torch.cat(predicted, dim=1)


def _analyzer_step(analyzer, logits, last):
    """Оригинальный AlignmentStreamAnalyzer.step; при rep_limit>2 повтор считается с rep_limit токенов."""
    from chatterbox.models.t3.inference.alignment_stream_analyzer import AlignmentStreamAnalyzer
    if rep_limit == 2:
        return AlignmentStreamAnalyzer.step(analyzer, logits, next_token=last)
    # оригинал срабатывает, когда в списке ≥3 токенов и 2 последних одинаковые.
    # Даём ему такой список, только если одинаковы последние rep_limit токенов.
    saved = (list(analyzer.generated_tokens) + [last])[-8:]
    same = len(saved) >= rep_limit and len(set(saved[-rep_limit:])) == 1
    analyzer.generated_tokens = saved[-3:] if same else []
    out = AlignmentStreamAnalyzer.step(analyzer, logits, next_token=None)
    analyzer.generated_tokens = saved
    return out


def install():
    global _installed
    if _installed:
        return
    from chatterbox.models.t3 import t3 as t3mod
    t3mod.T3.inference = inference
    _installed = True
