// Instance scripts of a custom level (headless), over a world of the test's own: the world's Script properties make them,
// OnScriptInit, OnActBite from the AI, a spitting animal launching its projectiles through Teleport and
// MoveWithFixedVelocity, objects gone from the world, Restart, saves and loads of their nvram, and errors kept to one script.
#include <math.h>

#include <algorithm>
#include <fstream>
#include <iterator>

#include "jpt_groff.h"
#include "jpt_script_plan.h"
#include "script_fixtures.h"
#include "script_world.h"

// Shaped as CE's Spitter sample (our own text): a level helper, projectiles and spitting animals.
static const char* kSpitter =
    "gSpits <- [];\n"
    "gSpitIndex <- 0;\n"
    "class SpitHelper extends LevelScript {\n"
    "  nvram = null;\n"
    "  constructor() { nvram = { index = 0 }; }\n"
    "  function OnScriptInit(bSaveGame) { gSpitIndex = bSaveGame ? nvram.index : 0; }\n"
    "  function OnPrepareSave() { nvram.index = gSpitIndex; }\n"
    "  function OnWorldPurge() { gSpits = []; }\n"
    "}\n"
    "class Spit extends CInstance {\n"
    "  constructor() { gSpits.append(this); print(\"spit made \" + GetInstanceName()); }\n"
    "  function Launch(v3At, r3At, v3Vel, iMs) { Teleport(v3At, r3At); MoveWithFixedVelocity(v3Vel, iMs, false); }\n"
    "  function destructor() { print(\"spit gone\"); }\n"
    "}\n"
    "class Spitter extends CAnimal {\n"
    "  nvram = null;\n"
    "  fInterval = 4.0; fSpeed = 7.0; fAhead = 0.5; fChance = 1.0;\n"
    "  constructor() { nvram = { fNext = -100.0, iShots = 0 }; }\n"
    "  function OnScriptInit(bSaveGame) { if (!bSaveGame) nvram.fNext = -100.0; print(\"spitter init \" + bSaveGame + \" next=\" + nvram.fNext + \" shots=\" + nvram.iShots); }\n"
    "  function OnPostLoad() { print(\"spitter loaded shots=\" + nvram.iShots); }\n"
    "  function OnActBite(pinsTarget, v3Loc, fDist, bFeint) {\n"
    "    local now = TP_Engine.GetElapsedSimTime();\n"
    "    if (now < nvram.fNext) return;\n"
    "    if (TP_Engine.GetRandFloatRanged(0.0, 0.9999999) >= fChance) return;\n"
    "    local head = pbbBoundaryBox(EBoundaryBoxes.ebbHEAD);\n"
    "    local at = v3GetHeadPos();\n"
    "    local delta = v3Loc - at;\n"
    "    local flat = Vector3(delta.x, delta.y, 0); flat.Normalise();\n"
    "    local dir = Vector3.YAxis() * head.r3Rot();\n"
    "    if (dir.Dot(flat) < 0.5) return;\n"
    "    nvram.fNext = now + fInterval;\n"
    "    nvram.iShots++;\n"
    "    gSpitIndex = (gSpitIndex + 1) % gSpits.len();\n"
    "    print(\"bite \" + (pinsTarget == null ? \"nothing\" : pinsTarget.GetInstanceName()) + \" \" + fDist + \" \" + bFeint);\n"
    "    gSpits[gSpitIndex].Launch(at + dir * fAhead, head.r3Rot(), delta * (fSpeed / delta.Length()), 60);\n"
    "  }\n"
    "}\n";

static World g_world;
static jpt_script_engine g_engine;
static uint32_t g_dino, g_dino2, g_player, g_spit0, g_spit1;

static void MakeWorld() {
    g_world = World{};
    g_dino = g_world.Add("Dilo-00", "CAnimal");
    g_dino2 = g_world.Add("Dilo-01", "CAnimal");
    g_player = g_world.Add("Anne", "CPlayer");
    g_spit0 = g_world.Add("Spit-00", "CInstance");
    g_spit1 = g_world.Add("Spit-01", "CInstance");
    g_world.Add("Rock-00", "CInstance");
    for (uint32_t d : {g_dino, g_dino2}) {
        g_world.objects[d].head = {0.0f, 0.0f, 1.5f};
        g_world.objects[d].boxes[3] = {1.0f, 0.0f, 0.0f, 0.0f};
    }
    g_engine = EngineOf(g_world);
}

static jpt_script_session* Level() {
    jpt_script_session* s = Session({{"scripts/spitter.nut", kSpitter}});
    jpt_script_session_destroy(s);
    MakeWorld();
    jpt_script_session_config config;
    memset(&config, 0, sizeof config);
    config.log = Capture;
    config.read = Read;
    config.instructions = 200000;
    config.allocator = &kFake;
    config.engine = &g_engine;
    s = jpt_script_session_create(&config);
    jpt_script_session_add_file(s, "scripts/spitter.nut");
    for (const char* object : {"Dilo-00", "Dilo-01"}) jpt_script_session_add_reference(s, "ops.scn", "Spitter", object, 0);
    for (const char* object : {"Spit-00", "Spit-01"}) jpt_script_session_add_reference(s, "ops.scn", "Spit", object, 0);
    jpt_script_session_add_reference(s, "ops.scn", "Spitter", "Rock-00", 0);
    jpt_script_session_add_reference(s, "ops.scn", "Spit", "Ghost-00", 0);
    g_lines.clear();
    return s;
}

static void Bite(jpt_script_session* s, uint32_t animal, float x, float y, float z, int feint = 0) {
    const float at[3] = {x, y, z};
    jpt_script_level_act_bite(s, animal, g_player, at, sqrtf(x * x + y * y + (z - 1.5f) * (z - 1.5f)), feint);
}

static std::string Hex(uint32_t h) {
    char text[16];
    snprintf(text, sizeof text, "%08X", h);
    return text;
}

static void test_spitter() {
    jpt_script_session* s = Level();
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_NEW_GAME);
    CHECK(jpt_script_session_has_vm(s));
    jpt_script_level_ready(s, 1);
    // The world's objects get their scripts; an object of another engine class and a missing one do not.
    CHECK(Has(Print("spit made " + Hex(g_spit0))) && Has(Print("spit made " + Hex(g_spit1))));
    CHECK(Count(Print("spitter init false next=-100 shots=0")) == 2);
    CHECK(Has("[script] level=ops.scn script=Spitter:Rock-00 result=disabled error=the class extends CAnimal, the object is a CInstance"));
    CHECK(Has("[script] level=ops.scn script=Spit:Ghost-00 result=missing error=the world has no object of that name"));
    int stepping = 0;
    CHECK(jpt_script_session_scripts(s, &stepping) == 5);

    // The AI bites: the head, its direction, a projectile placed ahead of it and sent at the target.
    g_world.time = 10.0f;
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    CHECK(Has(Print("bite " + Hex(g_player) + " 6 false")));
    CHECK(g_world.teleported.size() == 1 && g_world.teleported[0] == g_spit1);
    const WorldObject& spit = g_world.objects[g_spit1];
    CHECK(spit.position.x == 0.0f && fabsf(spit.position.y - 0.5f) < 1e-5f && fabsf(spit.position.z - 1.5f) < 1e-5f);
    CHECK(g_world.moves.size() == 1 && g_world.moves[0].handle == g_spit1 && fabsf(g_world.moves[0].velocity.y - 7.0f) < 1e-4f &&
          g_world.moves[0].milliseconds == 60);
    // Within the interval, and behind the head: nothing.
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f, 1);
    g_world.time = 20.0f;
    Bite(s, g_dino, 0.0f, -6.0f, 1.5f);
    CHECK(g_world.moves.size() == 1);
    // A feint spits too; an animal without a script, nothing.
    Bite(s, g_dino, 3.0f, 4.0f, 1.5f, 1);
    CHECK(g_world.moves.size() == 2 && Has(Print("bite " + Hex(g_player) + " 5 true")));
    Bite(s, g_player, 0.0f, 6.0f, 1.5f);
    CHECK(g_world.moves.size() == 2);

    // A projectile gone from the world: that spitter's script stops with the reason, the other goes on, nothing crashes.
    g_world.objects.erase(g_spit1);
    g_world.time = 30.0f;
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    CHECK(Contains("script=Spitter:Dilo-00") && Contains("callback=OnActBite") && Contains("Teleport: the object is no longer in the world"));
    g_world.time = 40.0f;
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    Bite(s, g_dino2, 0.0f, 6.0f, 1.5f);
    CHECK(g_world.moves.size() == 3 && g_world.moves[2].handle == g_spit0);
    jpt_script_session_destroy(s);
    CHECK(g_bytes == 0 && g_blocks.empty());
}

static void test_lifecycle() {
    jpt_script_session* s = Level();
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_NEW_GAME);
    jpt_script_level_ready(s, 1);
    g_world.time = 10.0f;
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    const unsigned first = jpt_script_session_generation(s);

    // A save keeps each instance script's nvram under its object.
    const std::vector<uint8_t> saved = SaveOf(s);
    std::vector<jpt::script::Entry> entries;
    std::string problem;
    CHECK(jpt::script::DecodeState(saved.data(), saved.size(), entries, problem));
    int instances = 0;
    for (const jpt::script::Entry& e : entries)
        if (e.kind == static_cast<uint8_t>(jpt::script::Kind::kInstance)) {
            instances++;
            CHECK(e.class_name == "Spitter" && (e.object == "Dilo-00" || e.object == "Dilo-01"));
        }
    CHECK(instances == 2);

    // Restart: the old VM and its objects are gone, the new world gets new ones of a new generation.
    g_lines.clear();
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_RESTART);
    CHECK(Count(Print("spit gone")) == 2 && jpt_script_session_generation(s) == first + 1);
    jpt_script_level_ready(s, 1);
    CHECK(Count(Print("spitter init false next=-100 shots=0")) == 2);
    g_world.time = 11.0f;
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    CHECK(g_world.moves.size() == 2);

    // The save loaded: nvram back, OnPostLoad, then OnScriptInit(true).
    g_lines.clear();
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_SAVE, &saved);
    jpt_script_level_ready(s, 1);
    CHECK(InOrder({"[script] print: spitter loaded shots=1", "[script] print: spitter init true next=14 shots=1"}));
    CHECK(Has(Print("spitter init true next=-100 shots=0")));
    g_world.time = 12.0f;
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    CHECK(g_world.moves.size() == 2);

    // A save from an older world that lacks an object: that entry is skipped with a line.
    std::vector<jpt::script::Entry> extra = entries;
    extra.push_back({jpt::script::Role::kCurrent, static_cast<uint8_t>(jpt::script::Kind::kInstance), "Spitter", "Dilo-09", {}, 0});
    const std::vector<uint8_t> more = jpt::script::EncodeState(extra);
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_SAVE, &more);
    jpt_script_level_ready(s, 1);
    CHECK(Has("[script] level=ops.scn save state of script=Spitter:Dilo-09 skipped: the level has no such instance script now"));

    // A transition into a level without scripts: the instance scripts are destroyed with their VM.
    g_lines.clear();
    Begin(s, "next.scn", JPT_SCRIPT_BEGIN_TRANSITION);
    CHECK(Count(Print("spit gone")) == 2 && !jpt_script_session_has_vm(s));
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    jpt_script_session_destroy(s);
    CHECK(g_bytes == 0 && g_blocks.empty());
}

static void test_budgets() {
    // An endless OnActBite runs out of its instruction budget: that script stops, the next call is refused quickly.
    const char* endless =
        "class Loop extends CAnimal { function OnActBite(a, b, c, d) { while (true) {} } }\n"
        "class Calm extends CAnimal { function OnActBite(a, b, c, d) { print(\"calm\"); } }\n";
    jpt_script_session* s = Session({{"scripts/loop.nut", endless}});
    jpt_script_session_destroy(s);
    MakeWorld();
    jpt_script_session_config config;
    memset(&config, 0, sizeof config);
    config.log = Capture;
    config.read = Read;
    config.instructions = 50000;
    config.allocator = &kFake;
    config.engine = &g_engine;
    s = jpt_script_session_create(&config);
    jpt_script_session_add_file(s, "scripts/loop.nut");
    jpt_script_session_add_reference(s, "l.scn", "Loop", "Dilo-00", 0);
    jpt_script_session_add_reference(s, "l.scn", "Calm", "Dilo-01", 0);
    g_lines.clear();
    Begin(s, "l.scn", JPT_SCRIPT_BEGIN_NEW_GAME);
    jpt_script_level_ready(s, 1);
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    CHECK(Contains("script=Loop:Dilo-00") && Contains("instruction budget exceeded (50000)"));
    Bite(s, g_dino, 0.0f, 6.0f, 1.5f);
    Bite(s, g_dino2, 0.0f, 6.0f, 1.5f);
    CHECK(Count("[script] level=l.scn script=Loop:Dilo-00") == 1 && Has(Print("calm")));
    jpt_script_session_destroy(s);
    CHECK(g_bytes == 0 && g_blocks.empty());
}

// SendLGMessage to game and level scripts, SendMessage to an object's script with its reply, ActivateSimStep and its save.
static const char* kMessages =
    "class Hud extends GameScript {\n"
    "  function OnMessage(s, p) { print(\"hud got \" + s + \" \" + p); if (s == \"Echo\") SendLGMessage(\"Echo\", p); }\n"
    "  function OnSimStep(dt) {}\n"
    "}\n"
    "class Rules extends LevelScript {\n"
    "  function OnMessage(s, p) { print(\"rules got \" + s); }\n"
    "  function OnLevelStart() { SendLGMessage(\"Start\", 3); print(\"reply \" + SendMessage(TP_Engine.GetPlayer(), \"Ask\", \"map0\")); }\n"
    "}\n"
    "class Runner extends CPlayer {\n"
    "  nvram = null;\n"
    "  constructor() { nvram = { steps = 0 }; }\n"
    "  function OnScriptInit(bSaveGame) { if (!bSaveGame) ActivateSimStep(true); print(\"runner stepping \" + bIsSimStepActive()); }\n"
    "  function OnSimStep(dt) { nvram.steps++; if (nvram.steps == 2) { SendLGMessage(\"Tired\", nvram.steps); ActivateSimStep(false); } }\n"
    "  function OnMessage(from, s, p) { print(\"runner got \" + s + \" \" + p + \" from \" + from); return \"ok \" + p; }\n"
    "}\n";

static void test_messages_and_steps() {
    jpt_script_session* s = Session({{"scripts/m.nut", kMessages}});
    jpt_script_session_destroy(s);
    MakeWorld();
    g_world.player = g_player;
    jpt_script_session_config config;
    memset(&config, 0, sizeof config);
    config.log = Capture;
    config.read = Read;
    config.instructions = 200000;
    config.allocator = &kFake;
    config.engine = &g_engine;
    s = jpt_script_session_create(&config);
    jpt_script_session_add_file(s, "scripts/m.nut");
    jpt_script_session_add_reference(s, "m.scn", "Runner", "Anne", 0);
    g_lines.clear();
    Begin(s, "m.scn", JPT_SCRIPT_BEGIN_NEW_GAME);
    jpt_script_level_ready(s, 1);
    CHECK(Has(Print("runner stepping true")));
    // The level script's message reaches the game script, not itself; the object's script answers its sender.
    CHECK(Has(Print("hud got Start 3")) && !Has(Print("rules got Start")));
    CHECK(Has(Print("runner got Ask map0 from null")) && Has(Print("reply ok map0")));
    // Steps: the instance's OnSimStep while active, its message to every game and level script, then off.
    Steps(s, 4);
    CHECK(Has(Print("hud got Tired 2")) && Has(Print("rules got Tired")));
    std::vector<uint8_t> saved = SaveOf(s);
    std::vector<jpt::script::Entry> entries;
    std::string problem;
    CHECK(jpt::script::DecodeState(saved.data(), saved.size(), entries, problem));
    for (const jpt::script::Entry& e : entries)
        if (e.object == "Anne") CHECK(e.flags == 0 && e.slots.size() == 1 && e.slots[0].value.i == 2);
    // Restart: the script turns it on again; a save made then keeps it on.
    g_lines.clear();
    Begin(s, "m.scn", JPT_SCRIPT_BEGIN_RESTART);
    jpt_script_level_ready(s, 1);
    Steps(s, 1);
    saved = SaveOf(s);
    CHECK(jpt::script::DecodeState(saved.data(), saved.size(), entries, problem));
    for (const jpt::script::Entry& e : entries)
        if (e.object == "Anne") CHECK(e.flags == jpt::script::kEntrySimStep);
    // The save keeps ActivateSimStep: after the load, OnScriptInit(true) does not turn it on and it still steps.
    g_lines.clear();
    Begin(s, "m.scn", JPT_SCRIPT_BEGIN_SAVE, &saved);
    jpt_script_level_ready(s, 1);
    CHECK(Has(Print("runner stepping true")));
    Steps(s, 1);
    CHECK(Has(Print("hud got Tired 2")));
    jpt_script_session_destroy(s);
    CHECK(g_bytes == 0 && g_blocks.empty());
}

static void test_message_depth() {
    jpt_script_session* s = Session({{"scripts/e.nut",
                                      "class A extends GameScript { function OnMessage(s, p) { SendLGMessage(\"x\", p + 1); } function OnLevelStart() { SendLGMessage(\"x\", 0); } }\n"
                                      "class B extends GameScript { function OnMessage(s, p) { print(\"b \" + p); SendLGMessage(\"x\", p + 1); } }\n"}});
    Begin(s, "e.scn", JPT_SCRIPT_BEGIN_NEW_GAME);
    jpt_script_level_ready(s, 1);
    CHECK(Contains("messages nested deeper than 16"));
    CHECK(Has(Print("b 0")) && !Contains("print: b 40"));
    Close(s);
}

// ActionType 99 (CE ScriptingReadme "ActionType extension interface"): the properties of its world group in OnScriptInit, by
// ESymbolType constant or name, groups, defaults and types; OnPostLoad; Run queued during the load and run after; OnSimStep
// while activated; nvram in saves by trigger and group; GetProp* outside OnScriptInit refused. An instance script's constructor
// reads its object's own properties (CE 0x00543B80); its OnScriptInit may not.
static const char* kActions =
    "class Opener extends ActionType {\n"
    "  nvram = null; strDoor = null; iTimes = 0; fWait = 0.0; bLoud = false; strInner = null; iInner = 0;\n"
    "  constructor() { nvram = { runs = 0 }; }\n"
    "  function OnScriptInit(ptrig) {\n"
    "    strDoor = GetPropString(esTActionSample);\n"
    "    iTimes = GetPropInt(\"LoopCount\", 7);\n"
    "    fWait = GetPropFloat(esInterval, 1.5);\n"
    "    bLoud = GetPropBool(esScriptP00 + 0, false);\n"
    "    if (BeginPropGroup(esA00)) { strInner = GetPropString(esTActionSample); iInner = GetPropInt(esFrame, -1); }\n"
    "    EndPropGroup();\n"
    "    local none = BeginPropGroup(\"A01\");\n"
    "    local hidden = GetPropString(esTActionSample);\n"
    "    EndPropGroup();\n"
    "    print(\"init \" + ptrig.GetInstanceName() + \" \" + strDoor + \" \" + iTimes + \" \" + fWait + \" \" + bLoud + \" \" + strInner + \" \" + iInner + \" \" + none + \" \" + hidden + \" \" + GetPropString(esTarget));\n"
    "    local t = GetGroffObjTransform(\"Marker\");\n"
    "    print(format(\"groff %.1f %.1f %.1f %.5f %.5f %.5f %.5f %.1f %s %s\", t[0].x, t[0].y, t[0].z, t[1].w, t[1].x, t[1].y, t[1].z, t[2],\n"
    "                 GetGroffObjTransform(\"Nobody\") == null ? \"null\" : \"x\", GetGroffObjTransform(\"\") == null ? \"null\" : \"x\"));\n"
    "    try { GetPropString(esTActionSample, \"x\"); } catch (e) { print(\"strdefault \" + e); }\n"
    "  }\n"
    "  function OnPostLoad(bSaveGame) { print(\"post \" + bSaveGame + \" runs=\" + nvram.runs); }\n"
    "  function GetDuration() { return iTimes * 0.5; }\n"
    "  function Run() {\n"
    "    nvram.runs++; print(\"run \" + strDoor + \" \" + nvram.runs); ActivateSimStep(true);\n"
    "    try { GetGroffObjTransform(\"Marker\"); } catch (e) { print(\"outside \" + e); }\n"
    "  }\n"
    "  function OnSimStep(fStep) { print(\"step \" + strDoor + \" \" + bIsSimStepActive()); ActivateSimStep(false); }\n"
    "}\n"
    "class Late extends ActionType { function Run() { GetPropInt(esFrame); } }\n"
    "class Picker extends CInstance {\n"
    "  strMap = null; iFrame = 0; fScale = 0.0;\n"
    "  constructor() { strMap = GetPropString(esScriptP00); iFrame = GetPropInt(\"Frame\", 5); fScale = GetGroffObjTransform(\"Marker\")[2]; }\n"
    "  function OnScriptInit(bSaveGame) {\n"
    "    local e = \"none\";\n"
    "    try { GetPropString(esScriptP00); } catch (x) { e = x; }\n"
    "    print(format(\"picker %s %s %d %.1f %s\", GetInstanceName(), strMap == null ? \"null\" : strMap, iFrame, fScale, e));\n"
    "  }\n"
    "}\n";

// A world file's object as CE's GetGroffObjTransform reads it (position, angles about X, Y, Z in radians, scale).
static int GroffMarker(void*, const char* name, float position[3], float euler[3], float* scale) {
    if (strcmp(name, "Marker")) return 0;
    const float p[3] = {1.0f, 2.0f, 3.0f}, e[3] = {0.3f, -0.7f, 1.1f};
    memcpy(position, p, sizeof p);
    memcpy(euler, e, sizeof e);
    *scale = 2.0f;
    return 1;
}

static void test_action_scripts() {
    jpt_script_session* s = Session({{"scripts/actions.nut", kActions}});
    jpt_script_session_destroy(s);
    MakeWorld();
    const uint32_t trigger = g_world.Add("Trig-00", "CInstance");
    const uint32_t map1 = g_world.Add("Map-01", "CInstance"), map2 = g_world.Add("Map-02", "CInstance");
    g_engine = EngineOf(g_world);
    g_engine.groff_transform = GroffMarker;
    jpt_script_session_config config;
    memset(&config, 0, sizeof config);
    config.log = Capture;
    config.read = Read;
    config.instructions = 200000;
    config.allocator = &kFake;
    config.engine = &g_engine;
    s = jpt_script_session_create(&config);
    jpt_script_session_add_file(s, "scripts/actions.nut");
    jpt_script_session_add_reference(s, "ops.scn", "Opener", "Trig-00", 1);
    jpt_script_session_add_reference(s, "ops.scn", "Late", "Trig-00", 1);
    jpt_script_session_add_reference(s, "ops.scn", "Picker", "Map-01", 0);
    jpt_script_session_add_reference(s, "ops.scn", "Picker", "Map-02", 0);
    const jpt_script_prop map_props[] = {{"Script", 5, 0, 0.0f, "Picker", -1}, {"ScriptP00", 5, 0, 0.0f, "map0", -1}, {"Frame", 3, 3, 0.0f, nullptr, -1}};
    const jpt_script_prop props[] = {{"ActionType", 3, 99, 0.0f, nullptr, -1}, {"ScriptAT", 5, 0, 0.0f, "Opener", -1}, {"Sample", 5, 0, 0.0f, "Gate", -1},
                                     {"LoopCount", 3, 3, 0.0f, nullptr, -1},   {"ScriptP00", 1, 1, 0.0f, nullptr, -1},     {"Interval", 3, 2, 0.0f, nullptr, -1},
                                     {"A00", 6, 0, 0.0f, nullptr, -1},         {"Sample", 5, 0, 0.0f, "Inner", 6},          {"Frame", 3, 4, 0.0f, nullptr, 6}};
    const int n = static_cast<int>(sizeof props / sizeof props[0]);
    g_lines.clear();
    CHECK(!jpt_script_level_add_action(s, "Opener", "Trig-00#0", trigger, props, n));
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_NEW_GAME);
    const int id = jpt_script_level_add_action(s, "Opener", "Trig-00#0", trigger, props, n);
    const int late = jpt_script_level_add_action(s, "Late", "Trig-00#1", trigger, nullptr, 0);
    jpt_script_level_add_instance_props(s, "Map-01", map_props, 3);
    CHECK(id == 1 && late == 2);
    jpt_script_level_run_action(s, id);
    CHECK(!Contains("run Gate"));
    jpt_script_level_ready(s, 1);
    const std::string init = Print("init " + Hex(trigger) + " Gate 3 1.5 true Inner 4 false null null");
    CHECK(Has(init));
    CHECK(InOrder({init.c_str(), "[script] print: post false runs=0", "[script] print: run Gate 1"}));
    // The rotation CE 1.0.135's own code builds for those angles (0x0045F4A0 per axis, 0x0041E230 for Z * (Y * X)), executed.
    CHECK(Has(Print("groff 1.0 2.0 3.0 0.76506 0.29689 -0.21567 0.52917 2.0 null null")));
    CHECK(Has(Print("outside ActionType.GetGroffObjTransform() called outside of ActionType or CInstance OnScriptInit()")));
    const std::string outside = " 2.0 GetPropString() called outside of ActionType or CInstance OnScriptInit()";
    CHECK(Has(Print("picker " + Hex(map1) + " map0 3" + outside)));
    CHECK(Has(Print("picker " + Hex(map2) + " null 5" + outside)));
    CHECK(Has(Print("strdefault GetPropString(symbol): expects an ESymbolType constant or a symbol name")));
    CHECK(jpt_script_level_action_duration(s, id) == 1.5f && jpt_script_level_action_duration(s, late) == 0.0f && jpt_script_level_action_duration(s, 9) == 0.0f);
    jpt_script_level_step(s, 0.1f);
    jpt_script_level_step(s, 0.1f);
    CHECK(Count(Print("step Gate true")) == 1);
    jpt_script_level_run_action(s, id);
    CHECK(Has(Print("run Gate 2")));
    jpt_script_level_run_action(s, late);
    CHECK(Contains("GetPropInt() called outside of ActionType or CInstance OnScriptInit()"));
    // A save keeps the action's nvram by its trigger and group, and its stepping.
    const std::vector<uint8_t> saved = SaveOf(s);
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_SAVE, &saved);
    CHECK(jpt_script_level_add_action(s, "Opener", "Trig-00#0", trigger, props, n) == 1);
    jpt_script_level_add_instance_props(s, "Map-01", map_props, 3);
    g_lines.clear();
    jpt_script_level_ready(s, 1);
    CHECK(Has(Print("post true runs=2")));
    CHECK(Has(Print("picker " + Hex(map1) + " map0 3" + outside)));
    jpt_script_level_step(s, 0.1f);
    CHECK(Has(Print("step Gate true")));
    // Restart: the script starts from its constructor.
    Begin(s, "ops.scn", JPT_SCRIPT_BEGIN_RESTART);
    jpt_script_level_add_action(s, "Opener", "Trig-00#0", trigger, props, n);
    g_lines.clear();
    jpt_script_level_ready(s, 1);
    CHECK(Has(Print("post false runs=0")));
    Close(s);
}

// The scripts of a real package (Cloning Facility), read only from the folder named; the scene is listed under its file name as the
// runtime map lists it, and the world is the model's.
static char* ReadDisk(void*, const char* path, size_t* size) {
    std::ifstream in(path, std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in && text.empty()) return nullptr;
    char* bytes = static_cast<char*>(malloc(text.size() + 1));
    memcpy(bytes, text.data(), text.size());
    *size = text.size();
    return bytes;
}

// An object's values in its world file, as src/host/level_actions_world.c gives them to the session.
static void WorldProps(const jpt_groff_t* world, const void* group, int parent, std::vector<jpt_script_prop>& out) {
    jpt_groff_value_t v;
    for (unsigned i = 0; jpt_groff_value_at(world, group, i, &v); i++) {
        const int at = static_cast<int>(out.size());
        out.push_back({v.key ? v.key : "", v.type, v.number, v.real, v.text, parent});
        if (v.type == JPT_GROFF_VALUE_GROUP) WorldProps(world, v.group, at, out);
    }
}

static std::vector<jpt_script_prop> ObjectProps(const jpt_groff_t* world, const char* name) {
    std::vector<jpt_script_prop> props;
    for (unsigned i = 0; i < jpt_groff_object_count(world); i++) {
        jpt_groff_object_t o;
        jpt_groff_object(world, i, &o);
        if (o.name && !strcmp(o.name, name) && o.has_values) WorldProps(world, o.values, -1, props);
    }
    return props;
}

// The game's registers as the host keeps them across script code (src/host/script_engine.c): bDead's native calls into the game,
// which leaves its answer (0, alive) in eax, inside the input read whose eax the game then copies its SInput from (sub_005F7EA0).
static uint32_t g_guest_eax, g_kept_eax;
static int g_script_depth, g_health_depth, g_health_calls;

static void KeepEnter(void*, const char*, const char*) {
    if (g_script_depth++ == 0) g_kept_eax = g_guest_eax;
}

static void KeepLeave(void*) {
    if (--g_script_depth == 0) g_guest_eax = g_kept_eax;
}

static int GuestHealth(void* user, uint32_t handle, float* hit_points, int* dead) {
    g_health_calls++;
    g_health_depth = g_script_depth;
    g_guest_eax = 0;
    return WorldHealth(user, handle, hit_points, dead);
}

static void CheckInputReadKeepsRegisters(jpt_script_session* s) {
    const jpt_script_input in{0u, 0u, 0.0f, 1.0f};
    jpt_script_input_result out{};
    const uint32_t sinput = 0x00710008u;
    g_engine.health = GuestHealth;
    g_engine.enter = KeepEnter;
    g_engine.leave = KeepLeave;
    g_health_calls = 0;
    g_guest_eax = sinput;
    jpt_script_level_input(s, &in, &out);
    CHECK(g_health_calls == 1 && g_health_depth >= 1);
    CHECK(g_script_depth == 0 && g_guest_eax == sinput);
    g_engine.enter = nullptr;
    g_engine.leave = nullptr;
    jpt_script_level_input(s, &in, &out);
    CHECK(g_health_calls == 2 && g_guest_eax == 0); // unbracketed: the read would return a null SInput
    g_engine.enter = KeepEnter;
    g_engine.leave = KeepLeave;
}

static void test_real_cloning_facility_scripts() {
    const char* folder = getenv("TRESPASSER_TEST_CLONING_FACILITY_SCRIPTS");
    if (!folder || !folder[0]) folder = "build/user_data/custom_levels/Cloning-Facility/TI~levels/scripts";
    if (!fs::exists(fs::path(folder) / "gamescript_hud.nut")) {
        printf("real package scripts: skipped (DATA UNAVAILABLE: no Cloning Facility at %s; TRESPASSER_TEST_CLONING_FACILITY_SCRIPTS names another)\n", folder);
        return;
    }
    printf("real package scripts: %s\n", folder);
    static const char* const kFiles[] = {"gamescript_hud.nut", "gamescript_inv.nut", "gamescript_map.nut", "instancescript_items.nut",
                                         "instancescript_player.nut", "levelscript_spitter.nut"};
    static const char* const kUsed[] = {"gamescript_hud.nut", "gamescript_inv.nut", "instancescript_player.nut", "levelscript_spitter.nut"};
    std::vector<std::string> paths;
    for (const char* file : kFiles) paths.push_back((fs::path(folder) / file).string());
    std::ifstream grf_file(fs::path(folder).parent_path() / "data" / "TI~ClnFcty.grf", std::ios::binary);
    const std::vector<uint8_t> grf((std::istreambuf_iterator<char>(grf_file)), std::istreambuf_iterator<char>());
    char problem_text[256];
    jpt_groff_t* world = grf.empty() ? nullptr : jpt_groff_open("TI~ClnFcty.grf", grf.data(), grf.size(), problem_text, sizeof problem_text);
    CHECK(world != nullptr);
    if (!world) return;
    const std::vector<jpt_script_prop> anne = ObjectProps(world, "Anne");
    CHECK(std::any_of(anne.begin(), anne.end(), [](const jpt_script_prop& p) { return !strcmp(p.key, "Class") && p.text && !strcmp(p.text, "Player"); }));
    CHECK(std::any_of(anne.begin(), anne.end(), [](const jpt_script_prop& p) { return !strcmp(p.key, "Script") && p.text && !strcmp(p.text, "CPlayerTI"); }));
    // As the retail world holds it: the level's Player-class object "Anne" merged into the one pre-made player, named "Player".
    g_world = World{};
    g_player = g_world.Add("Player", "CPlayer");
    g_world.player = g_player;
    g_engine = EngineOf(g_world);
    jpt_script_session_config config;
    memset(&config, 0, sizeof config);
    config.log = Capture;
    config.read = ReadDisk;
    config.instructions = 2000000;
    config.per_level_files = 1;
    config.allocator = &kFake;
    config.engine = &g_engine;
    jpt_script_session* s = jpt_script_session_create(&config);
    for (const std::string& path : paths) jpt_script_session_add_file(s, path.c_str());
    for (const char* file : kUsed) jpt_script_session_add_level_file(s, "TI~ClnFcty.scn", (fs::path(folder) / file).string().c_str());
    jpt_script_session_add_reference(s, "TI~ClnFcty.scn", "CPlayerTI", "Anne", 0);
    // CPlayerTI's fGetSpeedFactor: 1.1 times the request at full stamina; a save starts with OnScriptInit(true), not OnLevelStart.
    const auto started = [&](const char* how) {
        int stepping = 0;
        CHECK(jpt_script_session_has_vm(s));
        CHECK(Contains("[script] level=TI~ClnFcty.scn script=CPlayerTI:Anne object=player"));
        CHECK(Contains("callback level_start level=TI~ClnFcty.scn scripts=3") || Contains("callback script_init level=TI~ClnFcty.scn save=1 scripts=3"));
        CHECK(!Contains("result=disabled") && !Contains("result=missing") && !Contains("result=vm_disabled") && !Contains("error") && !Contains("skipped"));
        CHECK(jpt_script_session_scripts(s, &stepping) == 3 && stepping >= 1);
        CHECK(jpt_script_level_drives_player(s));
        CHECK(fabsf(jpt_script_level_speed_factor(s, g_player, 1.0f) - 1.1f) < 1e-4f);
        CHECK(jpt_script_level_jump_factor(s, g_player) > 0.0f);
        jpt_script_level_jump(s, g_player);
        jpt_script_level_step(s, 0.05f);
        jpt_script_level_step(s, 0.05f);
        CHECK(!Contains("error"));
        CheckInputReadKeepsRegisters(s);
        printf("real package scripts: CPlayerTI on the player after %s\n", how);
    };
    g_lines.clear();
    Begin(s, "TI~ClnFcty.scn", JPT_SCRIPT_BEGIN_NEW_GAME);
    jpt_script_level_add_instance_props(s, "Anne", anne.data(), static_cast<int>(anne.size()));
    jpt_script_level_ready(s, 1);
    started("a new game");

    const std::vector<uint8_t> saved = SaveOf(s);
    std::vector<jpt::script::Entry> entries;
    std::string problem;
    CHECK(jpt::script::DecodeState(saved.data(), saved.size(), entries, problem));
    CHECK(std::any_of(entries.begin(), entries.end(), [](const jpt::script::Entry& e) {
        return e.kind == static_cast<uint8_t>(jpt::script::Kind::kInstance) && e.class_name == "CPlayerTI" && e.object == "Anne";
    }));

    g_lines.clear();
    Begin(s, "TI~ClnFcty.scn", JPT_SCRIPT_BEGIN_SAVE, &saved);
    jpt_script_level_add_instance_props(s, "Anne", anne.data(), static_cast<int>(anne.size()));
    jpt_script_level_ready(s, 1);
    started("a loaded save");
    g_lines.clear();
    Begin(s, "TI~ClnFcty.scn", JPT_SCRIPT_BEGIN_RESTART);
    jpt_script_level_add_instance_props(s, "Anne", anne.data(), static_cast<int>(anne.size()));
    jpt_script_level_ready(s, 1);
    started("a restart");
    Begin(s, "TI~MegaJungle.scn", JPT_SCRIPT_BEGIN_TRANSITION);
    jpt_script_level_ready(s, 1);
    CHECK(!jpt_script_session_has_vm(s));
    g_lines.clear();
    Begin(s, "TI~ClnFcty.scn", JPT_SCRIPT_BEGIN_TRANSITION);
    jpt_script_level_add_instance_props(s, "Anne", anne.data(), static_cast<int>(anne.size()));
    jpt_script_level_ready(s, 1);
    started("a level transition");
    Close(s);
    jpt_groff_close(world);
}

// A CPlayer script for the level's player object finds the game's player and reads that object's own properties.
static void test_player_identity() {
    static const char* const kScript =
        "class Hero extends CPlayer {\n"
        "  body = null;\n"
        "  constructor() { body = GetPropString(\"Body\"); }\n"
        "  function OnScriptInit(bSaveGame) { print(\"hero \" + body + \" \" + (u4GetUniqueHandle() & 0xFFFF)); }\n"
        "}\n";
    jpt_script_session* s = Session({{"scripts/hero.nut", kScript}});
    jpt_script_session_destroy(s);
    g_world = World{};
    g_player = g_world.Add("Player", "CPlayer");
    g_world.player = g_player;
    g_engine = EngineOf(g_world);
    jpt_script_session_config config;
    memset(&config, 0, sizeof config);
    config.log = Capture;
    config.read = Read;
    config.instructions = 200000;
    config.allocator = &kFake;
    config.engine = &g_engine;
    s = jpt_script_session_create(&config);
    jpt_script_session_add_file(s, "scripts/hero.nut");
    jpt_script_session_add_reference(s, "hero.scn", "Hero", "Anne", 0);
    jpt_script_session_add_reference(s, "hero.scn", "Hero", "Nobody", 0);
    g_lines.clear();
    jpt_script_level_begin(s, "hero.scn", JPT_SCRIPT_BEGIN_NEW_GAME, nullptr, 0);
    const jpt_script_prop anne[] = {{"Class", 5, 0, 0.0f, "Player", -1}, {"Body", 5, 0, 0.0f, "$AnneBody", -1}};
    const jpt_script_prop nobody[] = {{"Class", 5, 0, 0.0f, "CInstance", -1}};
    jpt_script_level_add_instance_props(s, "Anne", anne, 2);
    jpt_script_level_add_instance_props(s, "Nobody", nobody, 1);
    jpt_script_level_ready(s, 1);
    CHECK(Has(Print("hero $AnneBody " + std::to_string(g_player & 0xFFFFu))));
    CHECK(Contains("[script] level=hero.scn script=Hero:Anne object=player"));
    // Only the level's Player-class object stands for the player: any other missing object is still reported.
    CHECK(Contains("[script] level=hero.scn script=Hero:Nobody result=missing error=the world has no object of that name"));
    CHECK(!Contains("script=Hero:Nobody object=player"));
    Close(s);
}

int main() {
    test_real_cloning_facility_scripts();
    test_player_identity();
    test_spitter();
    test_action_scripts();
    test_messages_and_steps();
    test_message_depth();
    test_lifecycle();
    test_budgets();
    printf("script_instance_tests: %lu checks, %lu failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
