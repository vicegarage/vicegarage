-- The ViceGarage app on the game's phone (family.h). Every mod of the ViceGarage family carries this file and writes it into VISE's
-- scripts folder with lines on top: MOD, its own name, ICON, the app's tile, and SPLASH, the picture shown as it opens. All copies run; they agree which one shows
-- the app (the newest BUILD, then the first name), and every mod sends that one its section over the event bus (family_wire.h).
-- The app is drawn onto the display of the phone in the hand, with VISE's UI kit (scripts\lib, part of VISE's install): a list with a
-- tab for each mod, a page for a row with a price or more to say, and a page for its question. A section can also have pages of its own (the
-- Cars tab): the mod sends the rows of the one shown now, and hears when Back is pressed there. Pad and keyboard both work.
local BUILD = 17  -- this script's own: raise it with every change, so the newest copy shows the app
local V = 1      -- the protocol's (family_wire.h)
local SELF = "vicegarage_app_" .. string.lower(MOD)
local g = vise.gameui
local ev = vise.events

local function say(s: string) vise.log("ViceGarage app (" .. MOD .. "): " .. s) end

local hasKit, UI = pcall(require, "ui_kit")
if not hasKit then UI = nil end
local Draw: any, Input: any = UI and UI.draw, UI and UI.input
-- letters >>
-- Letters the kit's font lacks (Chinese, Cyrillic) are in ONE picture for all scripts, made by VISE. One more letter: a new picture, and the
-- old one is gone at once; text drawn with it that is still on its way to the screen stops the game then. So no script of ours asks while any of
-- them draws such text: it tells the others, all leave those texts out for some frames, then it asks, and they are back with the new picture.
-- Also the kit's own text() and measure() ask for a letter they don't know: ours stand in front of them. Nothing of this happens in a
-- language without such letters. These lines are the same in every script of the ViceGarage family (tools/letters.luau, letters.py).
local Letters: any = { need = function(_t: any) end, tick = function(_dt: number, _framed: boolean) end }
if UI and UI.need_text and UI.text_ready then
    local HUSH, MOST = 5, 900  -- frames: without such text before a letter is asked for; for a picture that never comes
    local kit, bus, me = Draw, vise.events, tostring({})
    local given: { [string]: boolean } = {}  -- there, or asked for once: a letter Windows has no font for is not waited for again
    local known = 0
    local wanted: { string } = {}
    local busy: { [string]: number } = {}    -- the other scripts that are at it -> frames until we stop believing it
    local stage, left, stale = "", 0, 0

    local function high(s: any): boolean return type(s) == "string" and string.find(s, "[\196-\255]") ~= nil end
    local function tell(on: boolean) bus.emit("vicegarage.letters", { who = me, busy = on }) end
    local function collect(v: any)
        if type(v) == "table" then
            for _, x in pairs(v) do collect(x) end
        elseif high(v) and not given[v] and not UI.text_ready(v) then
            given[v] = true
            table.insert(wanted, v)
        end
    end
    -- Every text in it that may be drawn: before it is.
    function Letters.need(t: any)
        collect(t)
        if #wanted > 0 and stage == "" then
            stage, left = "hush", HUSH
            tell(true)
        end
    end
    -- Every frame. framed: the script runs the kit's frame itself in this one.
    function Letters.tick(dt: number, framed: boolean)
        for who, n in pairs(busy) do busy[who] = if n > 1 then n - 1 else nil end
        stale = if UI.text_ready() then 0 else stale + 1
        if stage == "" then return end
        left -= 1
        if stage == "hush" and left <= 0 then
            pcall(UI.need_text, table.concat(wanted))
            table.clear(wanted)
            stage, left = "make", MOST
        elseif stage == "make" and (left <= 0 or UI.text_ready()) then
            if #wanted > 0 then
                stage, left = "hush", 1  -- more came meanwhile: the others are still quiet
            else
                stage = ""
                tell(false)
            end
        end
        if not framed then  -- the kit looks for its new picture at the start of a frame
            kit.begin_frame(dt)
            kit.end_frame()
        end
    end
    local function hidden(s: any): boolean
        if not high(s) then return false end
        if not given[s] then
            if UI.text_ready(s) then
                known += 1
                if known > 3000 then table.clear(given) known = 0 end
                given[s] = true
            else
                Letters.need({ s })
            end
        end
        return stage ~= "" or next(busy) ~= nil or (stale > 0 and stale < MOST)
    end
    bus.on("vicegarage.letters", function(p: any)
        if type(p) ~= "table" or type(p.who) ~= "string" or p.who == me then return end
        busy[p.who] = if p.busy == true then MOST + 60 else nil
    end)
    Draw = setmetatable({
        text = function(s: string, x: number, y: number, o: any): (number, number)
            if hidden(s) then
                local size = o and o.size or 16
                return size * #s / 3, size
            end
            return kit.text(s, x, y, o)
        end,
        measure = function(s: string, size: number, ...): any
            if hidden(s) then return size * #s / 3 end
            return kit.measure(s, size, ...)
        end,
    }, { __index = kit }) :: any
end
-- letters <<
if UI then
    -- Enter, Backspace and the arrows of our own. Every other key is the player's: it comes through the game's controls (listen), whatever it was
    -- rebound to. The names are those of the launchers' keys, until the first press shows another.
    Input.bind("accept", { "RETURN" }, nil, "Shift")
    Input.bind("back", { "BACK" }, nil, "R")
    Input.bind("tab_left", {}, nil, "Tab")
    Input.bind("tab_right", {}, nil, "Q")
end

local here = false    -- our own plugin answered: without it this copy stays silent
local peers = {}      -- the other copies: script -> {v, build}
local owner = false   -- this copy shows the app
local sections = {}   -- mod -> its section, as the plugins sent it
local app: number? = nil
local picture: string? = nil
local wait = 0.0      -- seconds until the next try at the tile
local toldIcon = false
local splash: string? = nil  -- the splash picture, loaded at the first opening ("" when it can't be)
local notice: string? = nil -- the game's own page saying the kit is missing

local function hello(kind: string, answer: boolean?)
    ev.emit("vicegarage.app." .. kind, { v = V, build = BUILD, script = SELF, mod = MOD, answer = answer == true })
end

local function list()
    local out = {}
    for _, s in pairs(sections) do table.insert(out, s) end
    table.sort(out, function(a, b)
        if a.order ~= b.order then return (tonumber(a.order) or 0) < (tonumber(b.order) or 0) end
        return tostring(a.mod) < tostring(b.mod)
    end)
    return out
end

-- ---- text ----
-- The app's own texts in the game's language: the mods send the ones they have (family.cpp).
local function T(text: string): string
    for _, s in pairs(sections) do
        local to = type(s.words) == "table" and s.words[text]
        if type(to) == "string" then return to end
    end
    return text
end
local function clean(s: any): string
    local t = string.gsub(tostring(s or ""), "%c", " ")
    return t
end
-- How many letters: in UTF-8 one can be several bytes, and each is one piece to draw.
local function letters(s: string): number
    local _, n = string.gsub(s, "[^\128-\191]", "")
    return n
end
local function capital(s: string): string return string.upper(string.sub(s, 1, 1)) .. string.sub(s, 2) end
local function tabName(mod: string): string
    local n = string.gsub(mod, "^ViceGarage", "")
    if n == "" then return T("Garage") end
    if n == "Pics" then return T("Pictures") end
    return T(n)
end
-- A row's state in the list: what stands under its label, and what stands in the value's place ("9 spaces|Owned"). A price row has a
-- page with the whole state, so its line has only the first part of it.
local function stateOf(r: any): (string, string?)
    local s = clean(r.state)
    local cut = string.find(s, "|", 1, true)
    if cut then return string.sub(s, 1, cut - 1), string.sub(s, cut + 1) end
    local dot = r.slider and string.find(s, "  ·  ", 1, true)
    return if dot then string.sub(s, 1, dot - 1) else s, nil
end
local function wholeState(r: any): string
    local s = string.gsub(clean(r.state), "|", "  ·  ")
    return s
end

-- ---- the display of the phone in the hand ----
-- The phone shows a picture the game draws into. While the app is open it shows one of ours instead, and we draw into that.
local W, H = 690, 1206
local NATIVE = {
    model = "0xC9C4698B309482AE", right = "0x562E4C2A72A20A2F", left = "0xECDA45FE2912BC38", make = "0x1C97BB4B57671734", drop = "0xB349B42239365CDF",
    put = "0x8322B5196D98C143", shown = "0x05DB53CE80F94EE6", into = "0xD72A98A81AAF321E", screen = "0x92C93F43E72CA7D7", modelOf = "0x6DEF2C9A2589560C",
    ped = "0x6471F11FF69D8A77", off = "0xF863094301664992", on = "0xA29B3EAACAEDDFDA", pressed = "0x6A8DA5B50C5DE432",
} -- vise-validate: ignore
local function call(name: string, sig: string, ...: any): any
    local ok, r = pcall(vise.native.call, NATIVE[name], sig, ...)
    return if ok then r else nil
end
local function alive(h: any): boolean return h ~= nil and vise.native.handle_valid(h) == true end

local surface, phone, before, drawn = -1, nil :: any, -1, 0
local toldPaint = false

local function phoneInHand(): any
    local me = call("ped", "->h")
    if not alive(me) then return nil end
    local model = call("model", "h->u32", me)
    for _, hand in ipairs({ "right", "left" }) do
        local e = call(hand, "h->h", me)
        if alive(e) and type(model) == "number" and model ~= 0 and call("modelOf", "h->u32", e) == model then return e end
    end
    return nil
end
local function giveBack()
    if alive(phone) and before >= 0 then call("put", "h,i32,i32->i32", phone, 0, before) end
    if surface >= 0 then call("drop", "i32->", surface) end
    surface, phone, before, drawn = -1, nil, -1, 0
end
-- Draws a frame of the app. False when there is no phone to draw on.
local function show(paint: () -> ()): boolean
    local e = phoneInHand()
    if e == nil then return false end
    if phone ~= nil and phone ~= e then giveBack() end
    if surface < 0 then
        local id = call("make", "i32,i32,i32,b->i32", W, H, 28, false)
        if type(id) ~= "number" or id < 0 then return false end
        surface, drawn = id, 0
    end
    call("into", "i32->", surface)
    local ok, why = pcall(paint)
    call("into", "i32->", call("screen", "->i32") or 0)
    if not ok then
        if not toldPaint then toldPaint = true say("drawing failed: " .. tostring(why)) end
        return false
    end
    drawn += 1
    if phone == nil and drawn >= 3 then  -- an empty picture would flash
        local was = call("shown", "h,i32->i32", e, 0)
        before = if type(was) == "number" and was ~= surface then was else -1
        call("put", "h,i32,i32->i32", e, 0, surface)
        phone = e
        say("on the phone's display")
    end
    return true
end

-- ---- where the player is in the app ----
local open = false
local since = 0.0            -- seconds since the app opened: the splash shows first
local SPLASH_TIME = 0.9
local lost = 0.0             -- seconds without a phone to draw on
local hold = 0.0             -- the phone gets its buttons back this long after we close, so our Back does not close the phone too
local tab = ""               -- the mod whose tab is shown
local at: { [string]: number }, first: { [string]: number } = {}, {}  -- each tab's chosen row, and the first one shown
local inside: any = nil      -- the row whose page or question is shown: {mod, i, label}
local row = 1                -- the chosen thing on its page
local asking, yes = false, false

local function press(mod: string, i: number, key: string)
    ev.emit("vicegarage.app.press", { v = V, mod = mod, row = i - 1, key = key })
end
-- A section with pages of its own starts on its first one, with its rows as they are now.
local function comes(s: any) if s and s.pages then press(s.mod, 1, "open") end end
local function selects(r: any): boolean return clean(r.select) ~= "" end
local function hasPage(r: any): boolean return (r.change and r.slider) or (not r.change and not selects(r) and clean(r.note) ~= "") end
-- What can be chosen on a row's page.
local function things(r: any): { string }
    local out = {}
    if r.change and r.slider then table.insert(out, "value") end
    if selects(r) then table.insert(out, "select") end
    return out
end
-- The section and the rows shown now; what was chosen may be gone meanwhile.
local function now(): (any, { any }, any)
    local all = list()
    local s = nil
    for _, one in ipairs(all) do if one.mod == tab then s = one end end
    s = s or all[1]
    if not s then
        inside, asking = nil, false
        return nil, all, nil
    end
    tab = s.mod
    at[tab] = math.clamp(at[tab] or 1, 1, math.max(1, #s.rows))
    local r = nil
    if inside then
        r = inside.mod == tab and s.rows[inside.i] or nil
        if not r or r.label ~= inside.label or not (hasPage(r) or asking) then inside, asking, r = nil, false, nil end
    end
    if r and asking and not selects(r) then
        asking = false
        if not hasPage(r) then inside, r = nil, nil end
    end
    if r then row = math.clamp(row, 1, math.max(1, #things(r))) end
    return s, all, r
end

-- ---- the look, in the kit's units (the display is 1080 high and 618 wide) ----
-- The display shows colours much brighter than the screen does: these are linear light. The game draws some 360 pieces a frame for a
-- script, and every letter is one.
local BLACK, CARD, EDGE, WHITE, GREY = { 1, 1, 1 }, { 4, 4, 7 }, { 215, 215, 220 }, { 215, 215, 218 }, { 105, 105, 112 }
local PINK, INK, LINE = { 235, 22, 98 }, { 3, 1, 3 }, { 18, 17, 24 }
local LEFT, WIDE, TOP, BOTTOM = 27, 564, 158, 1050
local PIECES = 350

local function words(t: string, x: number, y: number, cap: number, face: string, c: any, align: string?, room: number?): number
    local size = Draw.cap_size(cap, face)
    local w = Draw.measure(t, size, face)
    if room and w > room then
        size *= room / w
        w = room
    end
    Draw.text(t, x, y, { size = size, face = face, color = c, align = align, capline = true })
    return w
end
-- Text over several lines. Its height.
local function lines(t: string, x: number, y: number, cap: number, face: string, c: any, room: number, only: boolean?): number
    local _, h = Draw.text(t, x, y, { size = Draw.cap_size(cap, face), face = face, color = c, wrap = room, line_gap = 5, capline = true, measure = only })
    return h
end
local function box(y: number, h: number, on: boolean, c: any?)
    if on then
        Draw.round_rect(LEFT - 6, y - 6, WIDE + 12, h + 12, 17, EDGE)
        Draw.round_rect(LEFT - 3, y - 3, WIDE + 6, h + 6, 14, BLACK)
    end
    Draw.round_rect(LEFT, y, WIDE, h, 11, c or CARD)
end

local function tallOf(r: any): number
    return if (stateOf(r)) ~= "" then 104 else 78
end
local GAP = 14

local head: (string) -> ()
local function tabs(s: any, all: { any })
    words("ViceGarage", LEFT, 46, 25, "bold", WHITE)
    local x = LEFT
    for _, one in ipairs(all) do
        local on = one == s
        local w = words(tabName(one.mod), x, 104, 18, if on then "bold" else "plain", if on then WHITE else GREY)
        if on then Draw.rect(x, 132, w, 4, PINK) end
        x += w + 36
    end
    if #all > 1 then words(Input.name("tab_left") .. " / " .. Input.name("tab_right"), LEFT + WIDE, 104, 15, "plain", GREY, "right") end
end

local function listPage(s: any, all: { any })
    local title, said = clean(s.title), clean(s.said)
    if title ~= "" then head(title) else tabs(s, all) end
    local TOP, BOTTOM = if title ~= "" then 112 else TOP, if said ~= "" then BOTTOM - 62 else BOTTOM
    if said ~= "" then
        Draw.rect(0, BOTTOM + 28, 618, 1080 - BOTTOM - 28, CARD)
        words(said, LEFT, BOTTOM + 48, 17, "bold", PINK, nil, WIDE)
    end
    local rows, chosen = s.rows, at[s.mod]
    if #rows == 0 then
        words(T("Nothing to set up yet."), LEFT, TOP + 20, 17, "plain", GREY)
        return
    end
    -- the first row shown: as far up as leaves the chosen one on the display
    local from = math.clamp(first[s.mod] or 1, 1, chosen)
    local need = 0
    for i = from, chosen do need += tallOf(rows[i]) + GAP end
    while from < chosen and need - GAP > BOTTOM - TOP do
        need -= tallOf(rows[from]) + GAP
        from += 1
    end
    first[s.mod] = from
    local y, last = TOP, from
    for i = from, #rows do
        local r = rows[i]
        local tall = tallOf(r)
        if y + tall > BOTTOM then break end
        last = i
        box(y, tall, i == chosen)
        local under, instead = stateOf(r)
        local value = instead or clean(r.value)
        local mid = y + tall / 2
        local taken = 0
        if r.change and not r.slider then
            Draw.shape("chevron_right", LEFT + WIDE - 40, mid - 11, 22, 22, PINK)
            taken = words(value, LEFT + WIDE - 46, mid - 9, 17, "bold", PINK, "right", 250) + 24
            Draw.shape("chevron_left", LEFT + WIDE - 46 - taken, mid - 11, 22, 22, PINK)
            taken += 30
        elseif r.open then
            Draw.shape("chevron_right", LEFT + WIDE - 40, mid - 11, 22, 22, GREY)
            taken = 24
            if value ~= "" then taken += words(value, LEFT + WIDE - 50, mid - 8, 16, "plain", GREY, "right", 200) end
        elseif value ~= "" then
            taken = words(value, LEFT + WIDE - 22, mid - 10, 19, "bold", if instead then PINK else WHITE, "right", 260)
        end
        local room = WIDE - 22 - 22 - taken - 20
        if under ~= "" then
            words(clean(r.label), LEFT + 22, y + 24, 20, "bold", WHITE, nil, room)
            words(under, LEFT + 22, y + 65, 16, "plain", GREY, nil, room)
        else
            words(clean(r.label), LEFT + 22, mid - 9, 18, "plain", if s.pages and not r.open and not selects(r) then GREY else WHITE, nil, room)
        end
        y += tall + GAP
    end
    if from > 1 then Draw.shape("tri_down", 300, TOP - 20, 18, 10, GREY, 180) end
    if last < #rows then Draw.shape("tri_down", 300, BOTTOM + 10, 18, 10, GREY) end
    -- What the chosen row does, where the list leaves room for it.
    local note = clean(rows[chosen].note)
    if last == #rows and from == 1 and note ~= "" and Draw.count() + letters(note) < PIECES and y + 10 + lines(note, LEFT, 0, 16, "plain", GREY, WIDE, true) < BOTTOM then
        lines(note, LEFT, y + 10, 16, "plain", GREY, WIDE)
    end
end

head = function(t: string)
    Draw.shape("chevron_left", LEFT - 6, 42, 32, 32, WHITE)
    words(t, LEFT + 38, 47, 23, "bold", WHITE, nil, WIDE - 40)
end
local function button(t: string, y: number, on: boolean, c: any?, ink: any?)
    box(y, 86, on, c)
    words(t, 309, y + 33, 20, "bold", ink or WHITE, "center", WIDE - 40)
end

local function rowPage(r: any)
    head(clean(r.label))
    local state = wholeState(r)
    if state ~= "" then words(state, LEFT, 106, 17, "plain", GREY, nil, WIDE) end
    local y = TOP + 6
    for i, what in ipairs(things(r)) do
        if what == "value" then
            box(y, 160, i == row)
            words(T("Price"), LEFT + 24, y + 34, 18, "plain", GREY)
            words(clean(r.value), LEFT + WIDE - 24, y + 28, 26, "bold", WHITE, "right", 380)
            local x0, wide = LEFT + 34, WIDE - 68
            local x = x0 + wide * math.clamp(tonumber(r.place) or 0, 0, 10) / 10
            Draw.rect(x0, y + 105, wide, 10, LINE)
            Draw.rect(x0, y + 105, x - x0, 10, PINK)
            Draw.shape("circle", x - 16, y + 94, 32, 32, WHITE)
            y += 160 + 28
        else
            button(capital(clean(r.select)), y, i == row)
            y += 86 + 28
        end
    end
    lines(clean(r.note), LEFT, y + 14, 17, "plain", GREY, WIDE)
end

local function askPage(r: any)
    head(clean(r.label))
    local q, rest = string.match(clean(r.ask), "^(.-%?)%s*(.*)$")
    if not q then q, rest = string.match(clean(r.ask), "^(.-？)%s*(.*)$") end  -- the wide question mark of Chinese and Japanese
    if not q then q, rest = clean(r.ask), "" end
    local y = 200
    y += lines(q, LEFT, y, 22, "bold", WHITE, WIDE) + 22
    if rest ~= "" then y += lines(rest, LEFT, y, 17, "plain", GREY, WIDE) + 22 end
    y += 24
    local sure = string.gsub(T("Yes, {action}"), "{action}", function() return clean(r.select) end)
    button(sure, y, yes, PINK, INK)
    button(T("No"), y + 116, not yes)
end

local function splashing(): boolean return since < SPLASH_TIME and splash ~= nil and splash ~= "" end

local function paint()
    Draw.rect(0, 0, 618, 1080, BLACK)
    if splashing() then
        Draw.image({ key = splash, name = SPLASH }, 0, 0, 618, 1080, { 255, 255, 255 })
        return
    end
    local s, all, r = now()
    if not s then
        words("ViceGarage", LEFT, 46, 25, "bold", WHITE)
        words(T("One moment..."), LEFT, TOP, 17, "plain", GREY)
    elseif r and asking then askPage(r) elseif r then rowPage(r) else listPage(s, all) end
end

-- ---- the buttons ----
-- The phone's home screen is still there underneath and hears the game's menu controls: they are off while the app is open.
local PHONE_KEYS = {
    0x911CB09E, 0x0DC15ADD, 0x6319DB71, 0x4403F97F, 0xB1DA5574, 0x05CA7C52,  -- up, down
    0xAD7FCC5B, 0x1AF81D9E, 0xA65EBAB4, 0x65F9EC5B, 0x82A9B758, 0xDEB34313,  -- left, right
    0x43DBF61F, 0x37933367, 0xC7B5340A, 0x308588E6, 0x22A3B800, 0x156F7119,  -- select, back
    0xFBD7B3E6, 0xA4DB0458, 0x6DB8C62F, 0xD596CFB0, 0x771D6E13, 0x7C0162C0,  -- the phone's other buttons
}
local BACK_KEYS = { [0x308588E6] = true, [0x22A3B800] = true, [0x156F7119] = true }
-- Not every press reaches the kit through VISE: a PlayStation pad without SDL, and the keys of a mod that has them rebound (JF PC Native
-- Controls), reach the game alone. The game says "not pressed" of a control that is off. So each is on for the moment it is asked about,
-- here and not by the kit, which keeps its first answer of a frame, and off again before the phone could hear it. Until a first button
-- was heard the phone keeps its own Back: there is always a way out.
local READ = {
    up = { 0x911CB09E, 0x0DC15ADD, 0x6319DB71 }, down = { 0x4403F97F, 0xB1DA5574, 0x05CA7C52 },
    left = { 0xAD7FCC5B, 0x1AF81D9E, 0xA65EBAB4 }, right = { 0x65F9EC5B, 0x82A9B758, 0xDEB34313 },
    accept = { 0x43DBF61F, 0x37933367, 0xC7B5340A }, back = { 0x308588E6, 0x22A3B800, 0x156F7119 },
    tab_left = { 0xCBD5B26E, 0xE624C062, 0xE885EF16 }, tab_right = { 0x110AD1D2, 0x91E9231C, 0x17BEC168 },
}
local heard = false
local down: { [string]: boolean } = {}
local answers: { [string]: () -> boolean } = {}
for a in pairs(READ) do answers[a] = function(): boolean return down[a] == true end end
local function phoneDeaf()
    for _, h in ipairs(PHONE_KEYS) do
        if heard or not BACK_KEYS[h] then call("off", "i32,u32,b->", 0, h, false) end
    end
end
-- The key that made the game hear something, for the names the app shows: { VISE's name, ours }.
local TYPED = { { "SPACE", "Space" }, { "SHIFT", "Shift" }, { "RETURN", "Enter" }, { "BACK", "Backspace" }, { "TAB", "Tab" }, { "Q", "Q" }, { "E", "E" }, { "R", "R" }, { "F", "F" } }
local typing = false
local function typed(action: string)
    typing = false
    for _, k in ipairs(TYPED) do
        local ok, is = pcall(vise.input.is_down, k[1])
        if ok and is == true then
            typing = true
            Input.bind(action, nil, nil, k[2])
            return
        end
    end
end
local function listen(dt: number)
    for a, list in pairs(READ) do
        local was = down[a]
        down[a] = false
        for _, h in ipairs(list) do
            call("on", "i32,u32,b->", 0, h, true)
            if call("pressed", "i32,u32->b", 0, h) == true then down[a] = true end
        end
        if down[a] and not was then typed(a) end
    end
    if Input.use_game_controls then Input.use_game_controls(answers) end  -- each time: the kit puts its own in when it starts
    Input.poll(dt)
    for a in pairs(READ) do
        if Input.held(a) then heard = true end
        if typing and down[a] and Input.set_device then Input.set_device("keyboard") end
    end
    phoneDeaf()
end

local function close()
    if not open then return end
    open, inside, asking, hold = false, nil, false, 0.35
    giveBack()
end

local function choose(mod: string, i: number, r: any)
    if clean(r.ask) == "" then return press(mod, i, "enter") end
    inside, asking, yes = { mod = mod, i = i, label = r.label }, true, false
end
local function leaveQuestion(r: any)
    asking = false
    if not hasPage(r) then inside = nil end
end

local function buttons()
    if splashing() then
        if Input.pressed("back") then close() end
        return
    end
    local s, all, r = now()
    local back, accept = Input.pressed("back"), Input.pressed("accept")
    local side = if Input.pressed("right") then "right" elseif Input.pressed("left") then "left" else nil
    local step = if Input.pressed("down") then 1 elseif Input.pressed("up") then -1 else 0
    if not s then
        if back then close() end
    elseif r and asking then
        if step ~= 0 then yes = step < 0 end
        if back or (accept and not yes) then leaveQuestion(r)
        elseif accept then
            press(inside.mod, inside.i, "enter")
            leaveQuestion(r)
        end
    elseif r then
        local can = things(r)
        row = math.clamp(row + step, 1, math.max(1, #can))
        if back then inside = nil
        elseif side and can[row] == "value" then press(inside.mod, inside.i, side)
        elseif accept and can[row] == "select" then choose(inside.mod, inside.i, r) end
    else
        local turn = if Input.pressed("tab_right") then 1 elseif Input.pressed("tab_left") then -1 else 0
        if turn ~= 0 and #all > 1 then
            local to = all[((table.find(all, s) or 1) - 1 + turn) % #all + 1]
            tab = to.mod
            comes(to)
            return
        end
        if back then
            if clean(s.title) ~= "" then return press(tab, 1, "back") end
            return close()
        end
        if s.pages and side then  -- a long page: eight rows on, or back
            at[tab] = math.clamp(at[tab] + (if side == "right" then 8 else -8), 1, math.max(1, #s.rows))
            return
        end
        local i = (at[tab] - 1 + step) % math.max(1, #s.rows) + 1  -- round from the last row to the first and back
        at[tab] = i
        local one = s.rows[i]
        if not one then return end
        if one.change and not one.slider then
            if side or accept then press(tab, i, side or "right") end
        elseif accept then
            if hasPage(one) then inside, row = { mod = tab, i = i, label = one.label }, 1
            elseif selects(one) then choose(tab, i, one) end
        end
    end
end

local function start(dt: number)
    if not UI then
        if notice then return end
        local h, why = g.page("ViceGarage", "The ViceGarage app needs VISE's UI kit: the scripts\\lib folder of VISE 1.0.1 or later. Install VISE again with its own installer.", { T("Back") }, 0, 6)
        if type(h) == "string" then notice = h else say("no page: " .. tostring(why)) end
        return
    end
    heard = false
    open, lost, inside, asking, tab, at, first, since = true, 0, nil, false, "", {}, {}, 0
    if splash == nil then
        local k, why = nil, "no splash named"
        if type(SPLASH) == "string" then k, why = g.picture_load(SPLASH) end  -- why: VISE's own reason, as when it has no room for more pictures
        splash = if type(k) == "string" then k else ""
        if splash == "" then say("no splash: " .. tostring(why)) end
    end
    for _, s in pairs(sections) do comes(s) end
    listen(dt)
    Input.settle()  -- the press that opened the app
    heard = false
end

-- ---- who shows the app ----
local function better(av: number, ab: number, an: string, bv: number, bb: number, bn: string): boolean
    if av ~= bv then return av > bv end
    if ab ~= bb then return ab > bb end
    return an < bn
end
local function elect()
    local mine = here
    if mine then
        for name, p in pairs(peers) do
            if better(p.v, p.build, name, V, BUILD, SELF) then mine = false break end
        end
    end
    if mine == owner then return end
    owner = mine
    close()
    if app then g.phone.app_remove(app) app = nil end
    sections = {}
    if owner then
        say(UI and "shows the app" or "shows the app; VISE's UI kit (scripts\\lib) is missing")
        wait = 0
        ev.emit("vicegarage.app.ask", { v = V })
    end
end

ev.on("vicegarage.app.here", function(p: any)
    if type(p) ~= "table" or p.mod ~= MOD or here then return end
    here = true
    hello("hello")
    elect()
end)
ev.on("vicegarage.app.gone", function(p: any)
    if type(p) ~= "table" then return end
    if p.mod == MOD and here then
        here = false
        hello("bye")
        elect()
    end
    if sections[p.mod] then
        sections[p.mod] = nil
    end
end)
ev.on("vicegarage.app.hello", function(p: any)
    if type(p) ~= "table" or type(p.script) ~= "string" or p.script == SELF then return end
    peers[p.script] = { v = tonumber(p.v) or 0, build = tonumber(p.build) or 0 }
    if here and not p.answer then hello("hello", true) end
    elect()
    -- A copy that just came (its mod started or was reloaded): its mod sends the section only once asked.
    if owner and not p.answer then ev.emit("vicegarage.app.ask", { v = V }) end
end)
ev.on("vicegarage.app.bye", function(p: any)
    if type(p) ~= "table" or type(p.script) ~= "string" or p.script == SELF then return end
    peers[p.script] = nil
    elect()
end)
ev.on("vicegarage.app.section", function(p: any)
    if not owner or type(p) ~= "table" or type(p.mod) ~= "string" or type(p.rows) ~= "table" then return end
    if (tonumber(p.v) or 0) ~= V then return end
    local was = sections[p.mod]
    if p.pages and (not was or was.page ~= p.page) then  -- another page: from the row it says
        at[p.mod], first[p.mod] = (tonumber(p.focus) or 0) + 1, nil
        if inside and inside.mod == p.mod then inside, asking = nil, false end
    end
    sections[p.mod] = p
    Letters.need(p)
end)
ev.on("vicegarage.app.letters", function(p: any)  -- all of a mod's texts, before anything is shown (family.cpp)
    if owner and type(p) == "table" then Letters.need(p.text) end
end)

vise.on_tick(function(dt: number)
    Letters.tick(dt, open)
    if hold > 0 and not open then  -- also when another copy shows the app by now
        listen(dt)
        if not Input.held("back") and not Input.held("accept") then hold -= dt end
    end
    if not owner then return end
    if not app then
        wait -= dt
        if wait > 0 then return end
        wait = 5
        if type(g) ~= "table" or not g.available() then return end
        if not picture then
            local k, why = g.picture_load(ICON)
            if type(k) ~= "string" then
                if not toldIcon then say("no icon: " .. tostring(why)) end
                toldIcon, wait = true, 60  -- tried again each minute, said once
                return
            end
            picture = k
        end
        local id = g.phone.app_add("vicegarage", "ViceGarage", picture)
        if type(id) == "number" then app = id say("on the phone") end
        return
    end
    if notice then
        local slot = g.page_poll(notice)
        if type(slot) == "number" and slot > 0 then g.page_close(notice) notice = nil end
        return
    end
    if g.phone.app_poll(app) == app and not open and hold <= 0 then start(dt) end
    if not open then return end
    since += dt
    listen(dt)
    buttons()
    if not open then return end
    if not g.phone.is_open() then
        close()
        hold = 0
        return
    end
    Draw.begin_frame(dt)
    Draw.set_screen(W, H)
    if show(paint) then lost = 0 else lost += dt end
    Draw.end_frame()
    if lost > 3 then
        say("no phone to draw on")
        close()
    end
end)

vise.on_unload(function(_why: string)
    close()
    if notice then g.page_close(notice) end
    if app then g.phone.app_remove(app) end
    if here then hello("bye") end
end)

ev.emit("vicegarage.app.mine", { v = V, mod = MOD })  -- is our plugin here? It answers with "here"
