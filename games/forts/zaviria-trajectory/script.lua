-- ZAVIRIA: траектория выстрела для Forts.
-- Пока целишься выбранным оружием — пунктир полёта снаряда, точка попадания и время полёта.
-- Считает по той же физике, что и обучение игры (гравитация снаряда, скорость выстрела GetFireVel), сопротивление воздуха не учитывается.
-- Только рисует: ничего не стреляет и не меняет в бою.

ZavTraj = ZavTraj or {}
ZavTraj.Dots = ZavTraj.Dots or {}
ZavTraj.Vel = {}
ZavTraj.Label = "zav_traj_time"
ZavTraj.LabelShown = false

-- самонаводящиеся ракеты летят не по дуге — для них не рисуем
ZavTraj.Skip = { missilelauncher = true, missilelauncher2 = true, missileswarm = true }

local STEP = 60        -- шаг пунктира, единиц мира
local MAX_DOTS = 160   -- длина пунктира (~9600 единиц)
local SMOOTH = 6       -- сглаживание прицела, кадров

local function UpdateDelta()
	if data and data.updateDelta then return data.updateDelta end
	return 0.04
end

local function Clear(fromIndex)
	for i = (fromIndex or 1), #ZavTraj.Dots do
		CancelEffect(ZavTraj.Dots[i])
		ZavTraj.Dots[i] = nil
	end
end

local function HideLabel()
	if ZavTraj.LabelShown then
		pcall(DeleteControl, "", ZavTraj.Label)
		ZavTraj.LabelShown = false
	end
end

local function ShowLabel(pos, text)
	local at = Vec3(pos.x, pos.y - 40)
	if not ZavTraj.LabelShown then
		ZavTraj.LabelShown = pcall(AddTextControl, "", ZavTraj.Label, text, ANCHOR_BOTTOM_CENTER, at, true, "Normal")
	else
		pcall(SetControlText, "", ZavTraj.Label, text)
		pcall(SetControlAbsolutePos, "", ZavTraj.Label, at)
	end
end

local function SmoothVel(v)
	table.insert(ZavTraj.Vel, v)
	if #ZavTraj.Vel > SMOOTH then table.remove(ZavTraj.Vel, 1) end
	local s = Vec3(0, 0)
	for i = 1, #ZavTraj.Vel do
		s.x = s.x + ZavTraj.Vel[i].x
		s.y = s.y + ZavTraj.Vel[i].y
	end
	s.x = s.x / #ZavTraj.Vel
	s.y = s.y / #ZavTraj.Vel
	return s
end

local function Gravity(id)
	local ammo = GetWeaponSelectedAmmo(id)
	if not ammo or ammo == "" then ammo = GetWeaponAmmo(id) end
	local ok, g = pcall(GetProjectileTypeGravity, ammo, GetLocalTeamId())
	if ok and g then return g end
	return GetConstant("Physics.Gravity")
end

local function DrawTrajectory()
	local id = GetLocalSelectedDeviceId()
	if not (id > 0 and IsDeviceFullyBuilt(id) and GetMouseAiming() and not ZavTraj.Skip[GetDeviceType(id)]) then
		ZavTraj.Vel = {}
		Clear()
		HideLabel()
		return
	end

	local vel = SmoothVel(GetFireVel(id))
	local speed = math.sqrt(vel.x * vel.x + vel.y * vel.y)
	if speed < 1 then Clear(); HideLabel(); return end
	local g = Gravity(id)
	local pos = GetWeaponBarrelPosition(id)

	-- полёт по времени: x = x0 + vx t, y = y0 + vy t + g t²/2 (ось y в Forts смотрит вниз)
	local dt = STEP / speed
	local t = 0
	local prev = Vec3(pos.x, pos.y)
	local index = 1
	local hitPos = nil
	local life = UpdateDelta() * 1.5 -- точки живут чуть дольше шага обновления, без мигания
	while index <= MAX_DOTS do
		t = t + dt
		local cur = Vec3(pos.x + vel.x * t, pos.y + vel.y * t + 0.5 * g * t * t)
		if CastGroundRay(prev, cur, TERRAIN_PROJECTILE) == RAY_HIT_TERRAIN then
			hitPos = GetRayHitPosition()
			local seg = Vec3Length(cur - prev)
			if seg > 0 then t = t - dt * (1 - Vec3Length(hitPos - prev) / seg) end
			break
		end
		local dir = cur - prev
		Vec3Unit(dir)
		local e = ZavTraj.Dots[index]
		if not e or not SetEffectPosition(e, cur) then
			e = SpawnEffect("effects/dash_bold.lua", cur)
			ZavTraj.Dots[index] = e
		else
			AddToEffectLifeSpan(e, life)
		end
		SetEffectDirection(e, dir)
		index = index + 1
		prev = cur
	end
	Clear(index)

	local labelAt = hitPos or prev
	ShowLabel(labelAt, string.format("%s%.1f s", hitPos and "x  " or "", t))
end

-- Рисует только у владельца: файл owner.lua лежит только на его ПК (друзьям для входа в лобби нужен сам мод, но у них он молчит)
ZavTraj.Owner = pcall(dofile, "mods/zaviria-trajectory/owner.lua") and ZavTrajOwner == true

local function Tick()
	if not ZavTraj.Owner then return end
	local ok, err = pcall(DrawTrajectory)
	if not ok and not ZavTraj.Reported then
		ZavTraj.Reported = true
		Log("ZAVIRIA trajectory: " .. tostring(err))
	end
end

-- OnDraw у скриптов модов игра не зовёт (только у карты), Update — зовёт у каждого скрипта (~25 раз в с)
function Update(frame)
	Tick()
end

function Load(gameStart)
	Log("ZAVIRIA trajectory: loaded, owner = " .. tostring(ZavTraj.Owner))
end
