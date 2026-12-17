#pragma once
// Linux: та часть GDI+, которой рисуют островок, оверлей и круговое меню, — поверх QPainter.
// Рисующий код общий с Windows; здесь только перевод вызовов. Углы дуг в GDI+ — по часовой стрелке, в Qt — против.
#include <QFont>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QImage>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QTextLayout>
#include <QTextOption>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <string>
#include <vector>

namespace Gdiplus {
    using REAL = float;
    using INT = int;
    using ARGB = uint32_t;
    using GraphicsState = unsigned;
    enum Status { Ok = 0, GenericError = 1, FontFamilyNotFound = 14 };
    enum SmoothingMode { SmoothingModeDefault, SmoothingModeAntiAlias, SmoothingModeHighQuality, SmoothingModeNone };
    enum TextRenderingHint { TextRenderingHintSystemDefault, TextRenderingHintAntiAlias, TextRenderingHintAntiAliasGridFit, TextRenderingHintClearTypeGridFit };
    enum InterpolationMode { InterpolationModeDefault, InterpolationModeHighQualityBicubic, InterpolationModeNearestNeighbor, InterpolationModeHighQuality };
    enum PixelOffsetMode { PixelOffsetModeDefault, PixelOffsetModeHalf, PixelOffsetModeHighQuality, PixelOffsetModeNone };
    enum StringAlignment { StringAlignmentNear, StringAlignmentCenter, StringAlignmentFar };
    enum StringFormatFlags { StringFormatFlagsNoWrap = 0x1000, StringFormatFlagsMeasureTrailingSpaces = 0x800, StringFormatFlagsNoClip = 0x4000 };
    enum StringTrimming { StringTrimmingNone, StringTrimmingCharacter, StringTrimmingWord, StringTrimmingEllipsisCharacter, StringTrimmingEllipsisWord, StringTrimmingEllipsisPath };
    enum FontStyle { FontStyleRegular = 0, FontStyleBold = 1, FontStyleItalic = 2, FontStyleBoldItalic = 3 };
    enum Unit { UnitWorld, UnitDisplay, UnitPixel, UnitPoint };
    enum LineCap { LineCapFlat = 0, LineCapSquare = 1, LineCapRound = 2 };
    enum DashCap { DashCapFlat = 0, DashCapRound = 2 };
    enum LineJoin { LineJoinMiter = 0, LineJoinBevel = 1, LineJoinRound = 2 };
    enum DashStyle { DashStyleSolid, DashStyleDash, DashStyleDot, DashStyleDashDot };
    enum CombineMode { CombineModeReplace, CombineModeIntersect, CombineModeUnion, CombineModeXor, CombineModeExclude };
    enum MatrixOrder { MatrixOrderPrepend = 0, MatrixOrderAppend = 1 };
    enum PixelFormat { PixelFormat32bppPARGB = 0xE200B, PixelFormat32bppARGB = 0x26200A };
    enum LinearGradientMode { LinearGradientModeHorizontal, LinearGradientModeVertical, LinearGradientModeForwardDiagonal, LinearGradientModeBackwardDiagonal };

    struct PointF {
        REAL X = 0, Y = 0;
        PointF() = default;
        PointF(REAL x, REAL y) : X(x), Y(y) {}
    };
    struct SizeF {
        REAL Width = 0, Height = 0;
        SizeF() = default;
        SizeF(REAL w, REAL h) : Width(w), Height(h) {}
    };
    struct RectF {
        REAL X = 0, Y = 0, Width = 0, Height = 0;
        RectF() = default;
        RectF(REAL x, REAL y, REAL w, REAL h) : X(x), Y(y), Width(w), Height(h) {}
        RectF(const PointF& p, const SizeF& s) : X(p.X), Y(p.Y), Width(s.Width), Height(s.Height) {}
        void Offset(REAL dx, REAL dy) { X += dx; Y += dy; }
        REAL GetLeft() const { return X; }
        REAL GetTop() const { return Y; }
        REAL GetRight() const { return X + Width; }
        REAL GetBottom() const { return Y + Height; }
        void Inflate(REAL dx, REAL dy) { X -= dx; Y -= dy; Width += 2 * dx; Height += 2 * dy; }
        bool Contains(REAL x, REAL y) const { return x >= X && x < X + Width && y >= Y && y < Y + Height; }
        bool Contains(const PointF& p) const { return Contains(p.X, p.Y); }
        QRectF Q() const { return QRectF(X, Y, Width, Height); }
    };

    class Color {
    public:
        Color() = default;
        Color(uint8_t r, uint8_t g, uint8_t b) : argb_(0xFF000000u | (r << 16) | (g << 8) | b) {}
        Color(uint8_t a, uint8_t r, uint8_t g, uint8_t b) : argb_((static_cast<uint32_t>(a) << 24) | (r << 16) | (g << 8) | b) {}
        explicit Color(ARGB argb) : argb_(argb) {}
        uint8_t GetA() const { return argb_ >> 24; }
        uint8_t GetR() const { return (argb_ >> 16) & 0xFF; }
        uint8_t GetG() const { return (argb_ >> 8) & 0xFF; }
        uint8_t GetB() const { return argb_ & 0xFF; }
        ARGB GetValue() const { return argb_; }
        static ARGB MakeARGB(uint8_t a, uint8_t r, uint8_t g, uint8_t b) { return Color(a, r, g, b).argb_; }
        QColor Q() const { return QColor(GetR(), GetG(), GetB(), GetA()); }
    private:
        ARGB argb_ = 0xFF000000u;
    };

    class Matrix {
    public:
        Matrix() = default;
        Matrix(REAL m11, REAL m12, REAL m21, REAL m22, REAL dx, REAL dy) : t_(m11, m12, m21, m22, dx, dy) {}
        void Translate(REAL dx, REAL dy, MatrixOrder order = MatrixOrderPrepend) { Apply(QTransform::fromTranslate(dx, dy), order); }
        void Scale(REAL sx, REAL sy, MatrixOrder order = MatrixOrderPrepend) { Apply(QTransform::fromScale(sx, sy), order); }
        void Rotate(REAL deg, MatrixOrder order = MatrixOrderPrepend) { QTransform r; r.rotate(deg); Apply(r, order); }
        const QTransform& Q() const { return t_; }
    private:
        void Apply(const QTransform& m, MatrixOrder order) { t_ = order == MatrixOrderPrepend ? m * t_ : t_ * m; }
        QTransform t_;
    };

    // ---------------------------------------------------------------- кисти и перья
    class Brush {
    public:
        virtual ~Brush() = default;
        virtual QBrush Q() const = 0;
    };
    class SolidBrush : public Brush {
    public:
        explicit SolidBrush(const Color& c) : color_(c) {}
        void SetColor(const Color& c) { color_ = c; }
        QBrush Q() const override { return QBrush(color_.Q()); }
    private:
        Color color_;
    };
    class LinearGradientBrush : public Brush {
    public:
        LinearGradientBrush(const PointF& p1, const PointF& p2, const Color& c1, const Color& c2) : p1_(p1), p2_(p2), c1_(c1), c2_(c2) {}
        LinearGradientBrush(const RectF& r, const Color& c1, const Color& c2, LinearGradientMode mode) : c1_(c1), c2_(c2) {
            p1_ = PointF(r.X, r.Y);
            p2_ = mode == LinearGradientModeHorizontal ? PointF(r.GetRight(), r.Y)
                : mode == LinearGradientModeVertical ? PointF(r.X, r.GetBottom())
                : mode == LinearGradientModeForwardDiagonal ? PointF(r.GetRight(), r.GetBottom()) : PointF(r.X, r.GetBottom());
            if (mode == LinearGradientModeBackwardDiagonal) p1_ = PointF(r.GetRight(), r.Y);
        }
        void SetBlend(const REAL* factors, const REAL* positions, INT count) { blend_.assign(factors, factors + count); pos_.assign(positions, positions + count); }
        void SetWrapMode(int) {}
        QBrush Q() const override {
            QLinearGradient g(p1_.X, p1_.Y, p2_.X, p2_.Y);
            Stops(g, c1_, c2_, blend_, pos_);
            return QBrush(g);
        }
        static void Stops(QGradient& g, const Color& from, const Color& to, const std::vector<REAL>& blend, const std::vector<REAL>& pos) {
            if (blend.empty()) { g.setColorAt(0, from.Q()); g.setColorAt(1, to.Q()); return; }
            for (size_t i = 0; i < blend.size(); ++i) {
                const float f = std::clamp(blend[i], 0.0f, 1.0f);
                const auto mix = [f](int a, int b) { return static_cast<int>(a + (b - a) * f + 0.5f); };
                g.setColorAt(std::clamp(pos[i], 0.0f, 1.0f), QColor(mix(from.GetR(), to.GetR()), mix(from.GetG(), to.GetG()), mix(from.GetB(), to.GetB()), mix(from.GetA(), to.GetA())));
            }
        }
    private:
        PointF p1_, p2_;
        Color c1_, c2_;
        std::vector<REAL> blend_, pos_;
    };
    class GraphicsPath;
    // градиент по форме — у нас только эллипсы: радиальный в рамке эллипса, от края (позиция 0) к центру (1), как в GDI+
    class PathGradientBrush : public Brush {
    public:
        explicit PathGradientBrush(const GraphicsPath* path);
        void SetCenterColor(const Color& c) { center_ = c; }
        void SetSurroundColors(const Color* colors, INT* count) { if (count && *count > 0) edge_ = colors[0]; }
        void SetBlend(const REAL* factors, const REAL* positions, INT count) { blend_.assign(factors, factors + count); pos_.assign(positions, positions + count); }
        QBrush Q() const override {
            QRadialGradient g(QPointF(0, 0), 1.0);
            std::vector<REAL> pos(pos_.size());
            for (size_t i = 0; i < pos_.size(); ++i) pos[i] = 1.0f - pos_[i]; // у GDI+ позиция 0 — край, у Qt 0 — центр
            LinearGradientBrush::Stops(g, edge_, center_, blend_, pos);
            QBrush b(g);
            QTransform t;
            t.translate(bounds_.center().x(), bounds_.center().y());
            t.scale(std::max(bounds_.width() * 0.5, 0.01), std::max(bounds_.height() * 0.5, 0.01));
            b.setTransform(t);
            return b;
        }
    private:
        QRectF bounds_;
        Color center_, edge_;
        std::vector<REAL> blend_, pos_;
    };
    class Pen {
    public:
        Pen(const Color& c, REAL width = 1.0f) : brush_(QBrush(c.Q())), width_(width) {}
        Pen(const Brush* b, REAL width = 1.0f) : brush_(b->Q()), width_(width) {}
        void SetStartCap(LineCap c) { cap_ = c; }
        void SetEndCap(LineCap c) { cap_ = c; }
        void SetLineCap(LineCap start, LineCap end, DashCap) { cap_ = std::max(start, end); }
        void SetLineJoin(LineJoin j) { join_ = j; }
        void SetDashStyle(DashStyle d) { dash_ = d; }
        void SetColor(const Color& c) { brush_ = QBrush(c.Q()); }
        void SetWidth(REAL w) { width_ = w; }
        QPen Q() const {
            QPen p(brush_, width_);
            p.setCapStyle(cap_ == LineCapRound ? Qt::RoundCap : cap_ == LineCapSquare ? Qt::SquareCap : Qt::FlatCap);
            p.setJoinStyle(join_ == LineJoinRound ? Qt::RoundJoin : join_ == LineJoinBevel ? Qt::BevelJoin : Qt::MiterJoin);
            if (dash_ == DashStyleDot) p.setStyle(Qt::DotLine);
            else if (dash_ == DashStyleDash) p.setStyle(Qt::DashLine);
            else if (dash_ == DashStyleDashDot) p.setStyle(Qt::DashDotLine);
            return p;
        }
    private:
        QBrush brush_;
        REAL width_;
        LineCap cap_ = LineCapFlat;
        LineJoin join_ = LineJoinMiter;
        DashStyle dash_ = DashStyleSolid;
    };

    // ---------------------------------------------------------------- шрифты и текст
    // есть ли семейство шрифта — ответ кэшируется: QFontDatabase::hasFamily дорогой, а спрашивают его на каждом кадре
    inline std::mutex& FontCacheMutex() { static std::mutex m; return m; }
    inline std::unordered_map<std::u16string, bool>& FontCache() { static std::unordered_map<std::u16string, bool> c; return c; }
    inline bool HasFamilyCached(const QString& name) {
        const std::u16string key = name.toStdU16String();
        {
            std::lock_guard lock(FontCacheMutex());
            if (const auto it = FontCache().find(key); it != FontCache().end()) return it->second;
        }
        const bool has = QFontDatabase::hasFamily(name);
        std::lock_guard lock(FontCacheMutex());
        if (FontCache().size() > 256) FontCache().clear();
        FontCache()[key] = has;
        return has;
    }

    class FontCollection {
    public:
        virtual ~FontCollection() = default;
        std::vector<QString> families;
        INT GetFamilyCount() const { return static_cast<INT>(families.size()); }
        Status GetFamilies(INT count, class FontFamily* out, INT* found) const;
    };
    class PrivateFontCollection : public FontCollection {
    public:
        Status AddFontFile(const wchar_t* path) {
            const int id = QFontDatabase::addApplicationFont(QString::fromWCharArray(path));
            if (id < 0) return GenericError;
            { std::lock_guard lock(FontCacheMutex()); FontCache().clear(); } // появились новые семейства
            for (const QString& f : QFontDatabase::applicationFontFamilies(id))
                if (std::find(families.begin(), families.end(), f) == families.end()) families.push_back(f);
            return Ok;
        }
    };
    class FontFamily {
    public:
        FontFamily() = default;
        explicit FontFamily(const wchar_t* name, const FontCollection* = nullptr) : name_(QString::fromWCharArray(name)) {}
        explicit FontFamily(const QString& name) : name_(name) {}
        bool IsAvailable() const { return !name_.isEmpty() && HasFamilyCached(name_); }
        bool IsStyleAvailable(INT style) const { return style == FontStyleRegular || IsAvailable() || true; }
        FontFamily* Clone() const { return new FontFamily(name_); }
        // Windows-шрифт, которого нет в Linux, — системный шрифт интерфейса
        QString Resolved() const { return IsAvailable() ? name_ : QFontDatabase::systemFont(QFontDatabase::GeneralFont).family(); }
        Status GetLastStatus() const { return IsAvailable() ? Ok : FontFamilyNotFound; }
        uint16_t GetEmHeight(INT style) const { return 2048; }
        uint16_t GetCellAscent(INT style) const;
        uint16_t GetCellDescent(INT style) const;
        uint16_t GetLineSpacing(INT style) const;
        Status GetFamilyName(wchar_t* out, int = 0) const { const auto s = name_.toStdWString(); std::copy(s.begin(), s.end(), out); out[s.size()] = 0; return Ok; }
    private:
        QString name_;
    };
    inline Status FontCollection::GetFamilies(INT count, FontFamily* out, INT* found) const {
        INT n = 0;
        for (; n < count && n < GetFamilyCount(); ++n) out[n] = FontFamily(families[static_cast<size_t>(n)]);
        if (found) *found = n;
        return Ok;
    }
    class Font {
    public:
        Font(const FontFamily* family, REAL emSize, INT style = FontStyleRegular, Unit = UnitPixel) : family_(family ? *family : FontFamily()), size_(emSize), style_(style) {}
        Font(const wchar_t* name, REAL emSize, INT style = FontStyleRegular, Unit = UnitPixel) : family_(name), size_(emSize), style_(style) {}
        REAL GetSize() const { return size_; }
        INT GetStyle() const { return style_; }
        Status GetFamily(FontFamily* out) const { *out = family_; return Ok; }
        REAL GetHeight(const class Graphics*) const { return static_cast<REAL>(QFontMetricsF(Q()).lineSpacing()); }
        REAL GetHeight(REAL) const { return static_cast<REAL>(QFontMetricsF(Q()).lineSpacing()); }
        bool IsAvailable() const { return true; }
        Status GetLastStatus() const { return Ok; }
        QFont Q() const {
            QFont f(family_.Resolved());
            f.setPixelSize(std::max(1, static_cast<int>(size_ + 0.5f)));
            f.setBold(style_ & FontStyleBold);
            f.setItalic(style_ & FontStyleItalic);
            f.setHintingPreference(QFont::PreferNoHinting);
            return f;
        }
    private:
        FontFamily family_;
        REAL size_;
        INT style_;
    };
    inline uint16_t FontFamily::GetCellAscent(INT style) const {
        Font f(this, 2048, style);
        return static_cast<uint16_t>(QFontMetricsF(f.Q()).ascent());
    }
    inline uint16_t FontFamily::GetCellDescent(INT style) const {
        Font f(this, 2048, style);
        return static_cast<uint16_t>(QFontMetricsF(f.Q()).descent());
    }
    inline uint16_t FontFamily::GetLineSpacing(INT style) const {
        Font f(this, 2048, style);
        return static_cast<uint16_t>(QFontMetricsF(f.Q()).lineSpacing());
    }
    class StringFormat {
    public:
        StringFormat() = default;
        StringFormat(const StringFormat* other) { if (other) *this = *other; }
        static const StringFormat* GenericTypographic() { static StringFormat s = [] { StringFormat f; f.typographic_ = true; return f; }(); return &s; }
        static const StringFormat* GenericDefault() { static StringFormat s; return &s; }
        void SetAlignment(StringAlignment a) { align_ = a; }
        void SetLineAlignment(StringAlignment a) { line_ = a; }
        void SetFormatFlags(INT f) { flags_ = f; }
        INT GetFormatFlags() const { return flags_; }
        void SetTrimming(StringTrimming t) { trim_ = t; }
        StringAlignment align_ = StringAlignmentNear, line_ = StringAlignmentNear;
        INT flags_ = 0;
        StringTrimming trim_ = StringTrimmingCharacter;
        bool typographic_ = false;
    };

    // ---------------------------------------------------------------- картинки
    class Image {
    public:
        virtual ~Image() = default;
        unsigned GetWidth() const { return static_cast<unsigned>(img_.width()); }
        unsigned GetHeight() const { return static_cast<unsigned>(img_.height()); }
        Status GetLastStatus() const { return img_.isNull() ? GenericError : Ok; }
        QImage& Q() { return img_; }
        const QImage& Q() const { return img_; }
    protected:
        QImage img_;
    };
    class Bitmap : public Image {
    public:
        // чужая память BGRA с предумноженной альфой — тот же порядок байт, что у QImage::Format_ARGB32_Premultiplied
        Bitmap(INT w, INT h, INT stride, PixelFormat format, uint8_t* bits) {
            img_ = QImage(bits, w, h, stride, format == PixelFormat32bppARGB ? QImage::Format_ARGB32 : QImage::Format_ARGB32_Premultiplied);
        }
        Bitmap(INT w, INT h, PixelFormat format = PixelFormat32bppPARGB) {
            img_ = QImage(std::max(1, w), std::max(1, h), format == PixelFormat32bppARGB ? QImage::Format_ARGB32 : QImage::Format_ARGB32_Premultiplied);
            img_.fill(Qt::transparent);
        }
        explicit Bitmap(const QImage& image) { img_ = image.convertToFormat(QImage::Format_ARGB32_Premultiplied); }
        explicit Bitmap(const wchar_t* file) { img_ = QImage(QString::fromWCharArray(file)).convertToFormat(QImage::Format_ARGB32_Premultiplied); }
        static Bitmap* FromFile(const wchar_t* file) { return new Bitmap(file); }
    };
    struct ColorMatrix { REAL m[5][5]; };
    class ImageAttributes {
    public:
        Status SetColorMatrix(const ColorMatrix* m, int = 0, int = 0) { opacity_ = m ? m->m[3][3] : 1.0f; return Ok; }
        REAL opacity_ = 1.0f;
    };

    // ---------------------------------------------------------------- фигуры
    class GraphicsPath {
    public:
        GraphicsPath() = default;
        Status AddLine(REAL x1, REAL y1, REAL x2, REAL y2) { To(x1, y1); p_.lineTo(x2, y2); return Ok; }
        Status AddLine(const PointF& a, const PointF& b) { return AddLine(a.X, a.Y, b.X, b.Y); }
        Status AddLines(const PointF* pts, INT n) {
            for (INT i = 0; i < n; ++i) { if (i == 0) To(pts[0].X, pts[0].Y); else p_.lineTo(pts[i].X, pts[i].Y); }
            return Ok;
        }
        Status AddArc(REAL x, REAL y, REAL w, REAL h, REAL start, REAL sweep) {
            const QRectF r(x, y, w, h);
            if (!open_) { QPainterPath tmp; tmp.arcMoveTo(r, -start); p_.moveTo(tmp.currentPosition()); open_ = true; }
            p_.arcTo(r, -start, -sweep);
            return Ok;
        }
        Status AddArc(const RectF& r, REAL start, REAL sweep) { return AddArc(r.X, r.Y, r.Width, r.Height, start, sweep); }
        Status AddBezier(REAL x1, REAL y1, REAL x2, REAL y2, REAL x3, REAL y3, REAL x4, REAL y4) { To(x1, y1); p_.cubicTo(x2, y2, x3, y3, x4, y4); return Ok; }
        Status AddBezier(const PointF& a, const PointF& b, const PointF& c, const PointF& d) { return AddBezier(a.X, a.Y, b.X, b.Y, c.X, c.Y, d.X, d.Y); }
        Status AddRectangle(const RectF& r) { p_.addRect(r.Q()); open_ = false; return Ok; }
        Status AddEllipse(REAL x, REAL y, REAL w, REAL h) { p_.addEllipse(QRectF(x, y, w, h)); open_ = false; return Ok; }
        Status AddEllipse(const RectF& r) { return AddEllipse(r.X, r.Y, r.Width, r.Height); }
        Status AddPolygon(const PointF* pts, INT n) { AddLines(pts, n); return CloseFigure(); }
        Status AddPath(const GraphicsPath* other, bool) { p_.addPath(other->p_); open_ = false; return Ok; }
        Status AddString(const wchar_t* text, INT len, const FontFamily* family, INT style, REAL emSize, const PointF& at, const StringFormat*) {
            Font f(family, emSize, style);
            const QFont q = f.Q();
            const QString s = len < 0 ? QString::fromWCharArray(text) : QString::fromWCharArray(text, len);
            p_.addText(at.X, at.Y + QFontMetricsF(q).ascent(), q, s);
            open_ = false;
            return Ok;
        }
        Status AddString(const wchar_t* text, INT len, const FontFamily* family, INT style, REAL emSize, const RectF& r, const StringFormat* fmt) {
            return AddString(text, len, family, style, emSize, PointF(r.X, r.Y), fmt);
        }
        Status CloseFigure() { p_.closeSubpath(); open_ = false; return Ok; }
        Status StartFigure() { open_ = false; return Ok; }
        Status Reset() { p_ = QPainterPath(); open_ = false; return Ok; }
        Status Transform(const Matrix* m) { if (m) p_ = m->Q().map(p_); return Ok; }
        GraphicsPath* Clone() const { auto* c = new GraphicsPath(); c->p_ = p_; c->open_ = open_; return c; }
        Status GetBounds(RectF* out, const Matrix* = nullptr, const Pen* = nullptr) const {
            const QRectF b = p_.boundingRect();
            *out = RectF(static_cast<REAL>(b.x()), static_cast<REAL>(b.y()), static_cast<REAL>(b.width()), static_cast<REAL>(b.height()));
            return Ok;
        }
        bool IsVisible(REAL x, REAL y) const { return p_.contains(QPointF(x, y)); }
        Status GetLastStatus() const { return Ok; }
        const QPainterPath& Q() const { return p_; }
    private:
        void To(REAL x, REAL y) { if (!open_) { p_.moveTo(x, y); open_ = true; } else p_.lineTo(x, y); }
        QPainterPath p_;
        bool open_ = false;
    };
    inline PathGradientBrush::PathGradientBrush(const GraphicsPath* path) : bounds_(path ? path->Q().boundingRect() : QRectF()) {}

    class Region {
    public:
        Region() = default;
        explicit Region(const RectF& r) { p_.addRect(r.Q()); }
        explicit Region(const GraphicsPath* path) { if (path) p_ = path->Q(); }
        const QPainterPath& Q() const { return p_; }
    private:
        QPainterPath p_;
    };

    // ---------------------------------------------------------------- Graphics
    class Graphics {
    public:
        explicit Graphics(Image* image) : target_(&image->Q()) {
            target_->setDotsPerMeterX(3780); // 96 dpi, как у GDI+: размер шрифта в пикселях не плывёт
            target_->setDotsPerMeterY(3780);
            p_.begin(target_);
            p_.setRenderHint(QPainter::Antialiasing, false);
            p_.setRenderHint(QPainter::TextAntialiasing, true);
        }
        ~Graphics() { p_.end(); }
        Graphics(const Graphics&) = delete;
        Graphics& operator=(const Graphics&) = delete;
        static Graphics* FromImage(Image* image) { return new Graphics(image); }

        void Flush() {}
        Status SetSmoothingMode(SmoothingMode m) { p_.setRenderHint(QPainter::Antialiasing, m == SmoothingModeAntiAlias || m == SmoothingModeHighQuality); return Ok; }
        Status SetTextRenderingHint(TextRenderingHint) { return Ok; }
        Status SetInterpolationMode(InterpolationMode m) { p_.setRenderHint(QPainter::SmoothPixmapTransform, m != InterpolationModeNearestNeighbor); return Ok; }
        Status SetPixelOffsetMode(PixelOffsetMode) { return Ok; }
        Status SetCompositingQuality(int) { return Ok; }
        Status Clear(const Color& c) {
            p_.save();
            p_.resetTransform();
            p_.setClipping(false);
            p_.setCompositionMode(QPainter::CompositionMode_Source);
            p_.fillRect(QRect(0, 0, target_->width(), target_->height()), c.Q());
            p_.restore();
            return Ok;
        }

        GraphicsState Save() { p_.save(); return ++depth_; }
        Status Restore(GraphicsState state) { while (depth_ >= state && depth_ > 0) { p_.restore(); --depth_; } return Ok; }
        Status TranslateTransform(REAL dx, REAL dy, MatrixOrder order = MatrixOrderPrepend) { Apply(QTransform::fromTranslate(dx, dy), order); return Ok; }
        Status ScaleTransform(REAL sx, REAL sy, MatrixOrder order = MatrixOrderPrepend) { Apply(QTransform::fromScale(sx, sy), order); return Ok; }
        Status RotateTransform(REAL deg, MatrixOrder order = MatrixOrderPrepend) { QTransform r; r.rotate(deg); Apply(r, order); return Ok; }
        Status ResetTransform() { p_.resetTransform(); return Ok; }
        Status MultiplyTransform(const Matrix* m, MatrixOrder order = MatrixOrderPrepend) { Apply(m->Q(), order); return Ok; }

        Status SetClip(const GraphicsPath* path, CombineMode mode = CombineModeReplace) { Clip(path->Q(), mode); return Ok; }
        Status SetClip(const RectF& r, CombineMode mode = CombineModeReplace) { QPainterPath p; p.addRect(r.Q()); Clip(p, mode); return Ok; }
        Status SetClip(const Region* r, CombineMode mode = CombineModeReplace) { Clip(r->Q(), mode); return Ok; }
        Status ResetClip() { p_.setClipping(false); return Ok; }

        Status FillRectangle(const Brush* b, REAL x, REAL y, REAL w, REAL h) { p_.fillRect(QRectF(x, y, w, h), b->Q()); return Ok; }
        Status FillRectangle(const Brush* b, const RectF& r) { return FillRectangle(b, r.X, r.Y, r.Width, r.Height); }
        Status DrawRectangle(const Pen* pen, REAL x, REAL y, REAL w, REAL h) { Stroke(pen); p_.drawRect(QRectF(x, y, w, h)); return Ok; }
        Status DrawRectangle(const Pen* pen, const RectF& r) { return DrawRectangle(pen, r.X, r.Y, r.Width, r.Height); }
        Status FillEllipse(const Brush* b, REAL x, REAL y, REAL w, REAL h) { Fill(b); p_.drawEllipse(QRectF(x, y, w, h)); return Ok; }
        Status FillEllipse(const Brush* b, const RectF& r) { return FillEllipse(b, r.X, r.Y, r.Width, r.Height); }
        Status DrawEllipse(const Pen* pen, REAL x, REAL y, REAL w, REAL h) { Stroke(pen); p_.drawEllipse(QRectF(x, y, w, h)); return Ok; }
        Status DrawEllipse(const Pen* pen, const RectF& r) { return DrawEllipse(pen, r.X, r.Y, r.Width, r.Height); }
        Status DrawLine(const Pen* pen, REAL x1, REAL y1, REAL x2, REAL y2) { Stroke(pen); p_.drawLine(QPointF(x1, y1), QPointF(x2, y2)); return Ok; }
        Status DrawLine(const Pen* pen, const PointF& a, const PointF& b) { return DrawLine(pen, a.X, a.Y, b.X, b.Y); }
        Status DrawLines(const Pen* pen, const PointF* pts, INT n) { Stroke(pen); p_.drawPolyline(Poly(pts, n)); return Ok; }
        Status DrawPolygon(const Pen* pen, const PointF* pts, INT n) { Stroke(pen); p_.drawPolygon(Poly(pts, n)); return Ok; }
        Status FillPolygon(const Brush* b, const PointF* pts, INT n) { Fill(b); p_.drawPolygon(Poly(pts, n), Qt::OddEvenFill); return Ok; }
        Status DrawArc(const Pen* pen, REAL x, REAL y, REAL w, REAL h, REAL start, REAL sweep) {
            Stroke(pen);
            QPainterPath p;
            QPainterPath tmp;
            tmp.arcMoveTo(QRectF(x, y, w, h), -start);
            p.moveTo(tmp.currentPosition());
            p.arcTo(QRectF(x, y, w, h), -start, -sweep);
            p_.drawPath(p);
            return Ok;
        }
        Status DrawArc(const Pen* pen, const RectF& r, REAL start, REAL sweep) { return DrawArc(pen, r.X, r.Y, r.Width, r.Height, start, sweep); }
        Status FillPath(const Brush* b, const GraphicsPath* path) { p_.fillPath(path->Q(), b->Q()); return Ok; }
        Status DrawPath(const Pen* pen, const GraphicsPath* path) { p_.strokePath(path->Q(), pen->Q()); return Ok; }

        Status DrawImage(Image* img, REAL x, REAL y, REAL w, REAL h) { p_.drawImage(QRectF(x, y, w, h), img->Q()); return Ok; }
        Status DrawImage(Image* img, const RectF& r) { return DrawImage(img, r.X, r.Y, r.Width, r.Height); }
        Status DrawImage(Image* img, REAL x, REAL y) { p_.drawImage(QPointF(x, y), img->Q()); return Ok; }
        Status DrawImage(Image* img, const RectF& dest, REAL sx, REAL sy, REAL sw, REAL sh, Unit, const ImageAttributes* attrs = nullptr) {
            const qreal was = p_.opacity();
            if (attrs) p_.setOpacity(was * std::clamp(attrs->opacity_, 0.0f, 1.0f));
            p_.drawImage(dest.Q(), img->Q(), QRectF(sx, sy, sw, sh));
            p_.setOpacity(was);
            return Ok;
        }

        Status DrawString(const wchar_t* text, INT len, const Font* font, const RectF& r, const StringFormat* fmt, const Brush* b) {
            const QString s = Str(text, len);
            p_.setFont(font->Q());
            p_.setPen(QPen(b->Q(), 0));
            QRectF box = Box(r, font);
            const QString shown = Elide(s, font, fmt, box);
            p_.drawText(box, Flags(fmt, box.width() > 0), shown);
            return Ok;
        }
        Status DrawString(const wchar_t* text, INT len, const Font* font, const PointF& at, const StringFormat* fmt, const Brush* b) {
            return DrawString(text, len, font, RectF(at.X, at.Y, 0, 0), fmt, b);
        }
        Status DrawString(const wchar_t* text, INT len, const Font* font, const PointF& at, const Brush* b) { return DrawString(text, len, font, at, nullptr, b); }
        Status MeasureString(const wchar_t* text, INT len, const Font* font, const RectF& layout, const StringFormat* fmt, RectF* out) {
            const QString s = Str(text, len);
            const QFontMetricsF fm(font->Q(), target_);
            const QRectF box = Box(layout, font);
            const bool wrap = box.width() > 0 && !(fmt && (fmt->flags_ & StringFormatFlagsNoWrap));
            QRectF b = fm.boundingRect(box.width() > 0 ? box : QRectF(0, 0, 1e6, 1e6), (wrap ? Qt::TextWordWrap : 0) | Qt::AlignLeft | Qt::AlignTop, s);
            const qreal pad = Pad(font, fmt);
            if (fmt && (fmt->flags_ & StringFormatFlagsMeasureTrailingSpaces)) b.setWidth(std::max(b.width(), fm.horizontalAdvance(s)));
            *out = RectF(layout.X, layout.Y, static_cast<REAL>(b.width() + 2 * pad), static_cast<REAL>(b.height()));
            return Ok;
        }
        Status MeasureString(const wchar_t* text, INT len, const Font* font, const RectF& layout, RectF* out) { return MeasureString(text, len, font, layout, nullptr, out); }
        Status MeasureString(const wchar_t* text, INT len, const Font* font, const PointF& at, const StringFormat* fmt, RectF* out) {
            return MeasureString(text, len, font, RectF(at.X, at.Y, 0, 0), fmt, out);
        }
        Status MeasureString(const wchar_t* text, INT len, const Font* font, const PointF& at, RectF* out) { return MeasureString(text, len, font, at, nullptr, out); }

        QPainter& Q() { return p_; }
    private:
        static QString Str(const wchar_t* text, INT len) { return len < 0 ? QString::fromWCharArray(text) : QString::fromWCharArray(text, len); }
        // GDI+ без GenericTypographic оставляет поле в 1/6 em слева и справа
        static qreal Pad(const Font* font, const StringFormat* fmt) { return fmt && fmt->typographic_ ? 0.0 : font->GetSize() / 6.0; }
        static QRectF Box(const RectF& r, const Font* font) { return QRectF(r.X, r.Y, r.Width, r.Height); }
        int Flags(const StringFormat* fmt, bool hasWidth) const {
            int f = 0;
            const StringAlignment a = fmt ? fmt->align_ : StringAlignmentNear, l = fmt ? fmt->line_ : StringAlignmentNear;
            f |= a == StringAlignmentCenter ? Qt::AlignHCenter : a == StringAlignmentFar ? Qt::AlignRight : Qt::AlignLeft;
            f |= l == StringAlignmentCenter ? Qt::AlignVCenter : l == StringAlignmentFar ? Qt::AlignBottom : Qt::AlignTop;
            if (hasWidth && !(fmt && (fmt->flags_ & StringFormatFlagsNoWrap))) f |= Qt::TextWordWrap;
            if (!hasWidth) f |= Qt::TextDontClip;
            return f;
        }
        QString Elide(const QString& s, const Font* font, const StringFormat* fmt, QRectF& box) const {
            const qreal pad = Pad(font, fmt);
            if (box.width() > 0) box.adjust(pad, 0, -pad, 0);
            if (!fmt || box.width() <= 0) return s;
            if (fmt->trim_ != StringTrimmingEllipsisCharacter && fmt->trim_ != StringTrimmingEllipsisWord) return s;
            if (!(fmt->flags_ & StringFormatFlagsNoWrap)) return s;
            return QFontMetricsF(font->Q(), target_).elidedText(s, Qt::ElideRight, box.width());
        }
        void Fill(const Brush* b) { p_.setPen(Qt::NoPen); p_.setBrush(b->Q()); }
        void Stroke(const Pen* pen) { p_.setPen(pen->Q()); p_.setBrush(Qt::NoBrush); }
        static QPolygonF Poly(const PointF* pts, INT n) { QPolygonF poly; for (INT i = 0; i < n; ++i) poly << QPointF(pts[i].X, pts[i].Y); return poly; }
        void Apply(const QTransform& m, MatrixOrder order) { p_.setTransform(order == MatrixOrderPrepend ? m * p_.transform() : p_.transform() * m); }
        void Clip(const QPainterPath& path, CombineMode mode) {
            if (mode == CombineModeReplace) { p_.setClipPath(path, Qt::ReplaceClip); return; }
            if (mode == CombineModeIntersect) { p_.setClipPath(path, p_.hasClipping() ? Qt::IntersectClip : Qt::ReplaceClip); return; }
            QPainterPath base; // остальные режимы — в координатах устройства
            if (p_.hasClipping()) base = p_.transform().map(p_.clipPath());
            else base.addRect(QRectF(0, 0, target_->width(), target_->height()));
            const QPainterPath add = p_.transform().map(path);
            QPainterPath result = mode == CombineModeExclude ? base.subtracted(add) : mode == CombineModeUnion ? base.united(add) : base.subtracted(add).united(add.subtracted(base));
            const QTransform keep = p_.transform();
            p_.resetTransform();
            p_.setClipPath(result, Qt::ReplaceClip);
            p_.setTransform(keep);
        }
        QImage* target_;
        QPainter p_;
        unsigned depth_ = 0;
    };
}
