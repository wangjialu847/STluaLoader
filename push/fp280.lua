-- fp280: one-shot Team.gold fingerprint for HUD gold = 280
-- Team layout (il2cpp object offsets): population@0x40 militaryPopulation@0x44
-- direction@0x48 enemyTeam@0x50 gold@0x58 ... GoldChanged(Action<int>)@0xD0
-- If c = gold cell: T = c-0x58; enemyTeam = c-8; GoldChanged = c+0x78; pop = c-0x18; mil = c-0x14
local V = 280
local cands = il.scan(V, 512, 0, 0, 1)
if type(cands) ~= 'table' then
  il.log("FP280 scan ERR: " .. tostring(cands))
  return
end
il.log("FP280 cands=" .. #cands .. " base=0x" .. string.lower(string.format("%x", il.base())))
local set = {}
for i = 1, #cands do set[cands[i]] = true end

-- Phase 1: mutual enemyTeam pointer pair (both golds == V). Only deref pointers
-- whose gold cell was just scanned (mapped) -> safe.
local npair = 0
for i = 1, #cands do
  local c = cands[i]
  if c % 8 == 0 then
    local enemy = il.read(c - 8, 'i64')
    if enemy and enemy ~= 0 then
      local egold = enemy + 0x58
      if set[egold] then
        local back = il.read(egold - 8, 'i64')
        if back == c - 0x58 then
          npair = npair + 1
          local pop = il.read(c - 0x18, 'i32')
          local mil = il.read(c - 0x14, 'i32')
          il.log(string.format("FP280 PAIR a_team=0x%x a_gold@0x%x b_team=0x%x b_gold@0x%x pop=%s mil=%s",
            c - 0x58, c, enemy, egold, tostring(pop), tostring(mil)))
        end
      end
    end
  end
end
il.log("FP280 pairs=" .. npair)

-- Phase 2 fallback: GoldChanged delegate non-null (HUD subscribed)
if npair == 0 then
  local ncand = 0
  for i = 1, #cands do
    local c = cands[i]
    if c % 8 == 0 then
      local gc = il.read(c + 0x78, 'i64')
      if gc and gc ~= 0 then
        ncand = ncand + 1
        local pop = il.read(c - 0x18, 'i32')
        local mil = il.read(c - 0x14, 'i32')
        local dir = il.read(c - 0x10, 'i32')
        il.log(string.format("FP280 CAND team=0x%x gold@0x%x gc=0x%x pop=%s mil=%s dir=%s",
          c - 0x58, c, gc, tostring(pop), tostring(mil), tostring(dir)))
      end
    end
  end
  il.log("FP280 cands2=" .. ncand)
end
il.log("FP280 done")
