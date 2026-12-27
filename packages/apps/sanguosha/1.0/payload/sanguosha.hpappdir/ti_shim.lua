-- ti_shim.lua -- TI-Lua（Lua 5.1 + platform/gc/on/timer/image）到 nbapp 的兼容层。
--
-- 画东西全部走 host()：那是 C 侧的 nblua_set_host 回调（见 main.c）。
-- 游戏本体（Expansion 的 21 个 .lua）一行不改，按原来的顺序依次跑。

local W, H = 320, 240

-- Lua 5.1 -> 5.4
if not table.getn then table.getn = function(t) return #t end end
if not table.maxn then
  table.maxn = function(t)
    local m = 0
    for k in pairs(t) do if type(k) == "number" and k > m then m = k end end
    return m
  end
end
if not unpack then unpack = table.unpack end
if not math.pow then math.pow = function(a, b) return a ^ b end end
if not string.gfind then string.gfind = string.gmatch end

local cur_r, cur_g, cur_b = 0, 0, 0
local function rgb()
  return cur_r * 65536 + cur_g * 256 + cur_b
end

gc = {}
function gc:setColorRGB(r, g, b) cur_r, cur_g, cur_b = r, g, b end
function gc:setPen(w) end
function gc:setFont(f, s, sz) host("setfont", sz) end
function gc:drawString(s, x, y, pos)
  host("text", x, y, rgb(), tostring(s))
end
function gc:getStringWidth(s)
  return tonumber(host("measure", 0, 0, 0, tostring(s))) or 0
end
function gc:getStringHeight(s) return 12 end
function gc:drawRect(x, y, w, h) host("rect", x, y, w, h, rgb()) end
function gc:fillRect(x, y, w, h) host("fill", x, y, w, h, rgb()) end
function gc:drawLine(x1, y1, x2, y2) host("line", x1, y1, x2, y2, rgb()) end
function gc:drawImage(img, x, y) host("drawimg", x, y, 0, img.data or img) end
function gc:fillPolygon(p) end
function gc:fillPolyLine(p) end
function gc:drawPolyLine(p) end
function gc:drawArc(x, y, r, a1, a2) end

platform = { apiLevel = '2.0' }
platform.window = {}
function platform.window:invalidate() host("invalid") end
function platform.window:getGC() return gc end
function platform.window:width() return W end
function platform.window:height() return H end

on = {}
timer = {}
local timer_on = false
function timer.start(ms) timer_on = true; host("timer", ms or 0) end
function timer.stop() timer_on = false; host("timer", 0) end
function timer.getMilliSecCounter() return 0 end

image = {}
function image.new(str)
  local w = string.unpack("<I4", str, 1)
  local h = string.unpack("<I4", str, 5)
  return setmetatable({ w = w, h = h, data = str },
    { __index = function() return function() end end })
end
function image.width(i) return i.w end
function image.height(i) return i.h end

var = {}
function var.recall(k) return nil end
function var.store(k, v) end

D2Editor = {}
function D2Editor.newRichText()
  return setmetatable({}, { __index = function() return function() end end })
end
