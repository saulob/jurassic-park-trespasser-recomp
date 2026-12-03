// The centralised content exclusion: names matched whole, imports, links, installed and cached packages, the play check and the
// game's own activation. Every package here is synthetic; no real package is read.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include "custom_levels.h"
#include "jpt_content_exclusion.h"
#include "jpt_custom_level.h"
#include "level_fixtures.h"
#include "utf8.h"

namespace fs = std::filesystem;
using namespace jpt;
using namespace fixtures;
using Files = std::vector<std::pair<std::string, std::string>>;

void WriteZip(const fs::path& file, const Files& files, unsigned attributes);

namespace {

int g_checks = 0, g_failures = 0;
fs::path g_scratch;

#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_failures;                                               \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

bool InScratch(const fs::path& path) {
    std::error_code ec;
    const fs::path temp = fs::weakly_canonical(fs::temp_directory_path(), ec), full = fs::weakly_canonical(path, ec);
    const std::string t = Utf8(temp), f = Utf8(full), s = Utf8(fs::weakly_canonical(g_scratch, ec));
    return !ec && !t.empty() && !s.empty() && s.size() > t.size() && f.rfind(s, 0) == 0 && s.rfind(t, 0) == 0 && full != temp;
}

void Write(const fs::path& file, const std::string& bytes) {
    if (!InScratch(file)) return;
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary) << bytes;
}

void WriteTree(const fs::path& dir, const Files& files) {
    for (const auto& [path, bytes] : files) Write(dir / PathFromUtf8(path), bytes);
}

fs::path Fresh(const std::string& name) {
    const fs::path dir = g_scratch / PathFromUtf8(name);
    std::error_code ec;
    if (!InScratch(dir)) return {};
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

Files operator+(Files a, const Files& b) {
    a.insert(a.end(), b.begin(), b.end());
    return a;
}

std::string Scene(const std::string& world) { return Container({{"Header", HeaderSection(world, 22)}}); }

Files Shaped(const std::string& folder, const std::string& stem, const std::vector<int>& actions = {}) {
    WorldShape shape;
    shape.terrain = stem;
    shape.meshes.push_back({"Crate-00", "Map\\" + stem + "\\crate.bmp"});
    shape.actions = actions;
    return {{folder + stem + ".scn", Scene(stem + ".grf")}, {folder + stem + ".grf", MakeWorld(shape)}, {folder + stem + "-130.pid", Set(stem)},
            {folder + stem + "-130.swp", "swap of " + stem}, {folder + stem + ".wtd", "terrain of " + stem}};
}
Files Ready(const std::string& folder, const std::string& stem) { return Shaped(folder, stem); }
Files Limited(const std::string& folder, const std::string& stem) { return Shaped(folder, stem, {99}); }

const LevelPackage* Listed(const std::vector<LevelPackage>& packages, const std::string& id) {
    for (const LevelPackage& p : packages)
        if (p.id == id) return &p;
    return nullptr;
}

bool Activates(const fs::path& user, const std::string& id, const std::string& scene, std::string* error = nullptr) {
    jpt_custom_level_request_t request{};
    char text[256] = "";
    std::snprintf(request.package, sizeof request.package, "%s", id.c_str());
    std::snprintf(request.scene, sizeof request.scene, "%s", scene.c_str());
    const bool started = jpt_custom_level_activate(Utf8(user).c_str(), &request, text, sizeof text) != 0;
    if (error) *error = text;
    jpt_custom_level_deactivate();
    return started;
}

bool Renamed(const fs::path& from, const fs::path& to) {
    std::error_code ec;
    fs::rename(from, to, ec);
    return !ec;
}

void TestNames() {
    for (const char* name : {"Cloning-Facility", "CloningFacility", "cloning facility", "CLONING_FACILITY.zip", "Cloning.Facility.7z", "TI~levels", "ti~LEVELS",
                             "TI~ClnFcty.scn", "ti~clnfcty.SCN", "TI~MegaJungle.scn", "TI~StonePass.scn", "MegaJungle", "Mega Jungle", "Stone Pass", "Stone-Pass.rar",
                             "TI~Levels Base Package", "Return to Jurassic Park", "RTJP", "RTJP: Return To Jurassic Park - Outdated 2013 Version",
                             "Return to Jurassic Park, outdated 2013 version", "Jurassic Park: Primal Instinct", "Trespasser: Isla Sorna", "Site C", "site-c"})
        CHECK(jpt_content_excluded_name(name));
    for (const char* name : {"TI~alpha.scn", "TI~alpha", "Trespasser Reborn", "Stone Passage", "StonePass2", "Cloning Facility Remix", "Cloning", "Facility", "Site Charlie", "Sitecore", "Mega Jungle Escape",
                             "Jungle", "Lost Jungle 2", "Return to Jurassic Park 2", "Trespasser HD - Beach Final", "Escape From The Lost World",
                             "Trespasser 2020: A Trespasser Modding Starter Kit", "Isla Sorna Novel Mod", "data", "", "..", "~", "ti"})
        CHECK(!jpt_content_excluded_name(name));
    CHECK(!jpt_content_excluded_name(nullptr) && !jpt_content_excluded_id(nullptr) && !jpt_content_excluded_path(nullptr));
    CHECK(!jpt_content_excluded_name(std::string(400, 'a').c_str()) && jpt_content_excluded_name((std::string(200, ' ') + "Site C").c_str()));

    CHECK(jpt_content_excluded_id("Cloning-Facility") && jpt_content_excluded_id("Cloning-Facility-2") && jpt_content_excluded_id("Stone-Pass-17"));
    CHECK(!jpt_content_excluded_id("Cloning-Facility-2013") && !jpt_content_excluded_id("Stone-Passage-2") && !jpt_content_excluded_id("-2"));

    CHECK(jpt_content_excluded_path("Pack/TI~levels/data/x.scn") && jpt_content_excluded_path("Pack\\data\\TI~StonePass.scn") && jpt_content_excluded_path("Site C/readme.txt") &&
          jpt_content_excluded_path("a//Cloning-Facility.zip"));
    CHECK(!jpt_content_excluded_path("Pack/data/alpha.scn") && !jpt_content_excluded_path("Pack/TI~alpha/x.scn") && !jpt_content_excluded_path("") && !jpt_content_excluded_path("/"));
    CHECK(std::string(JPT_CONTENT_NOT_SUPPORTED) == "Not Supported");
}

void TestImports() {
    const fs::path user = Fresh("import user"), game = Fresh("import game") / "versions" / "en" / "data", in = Fresh("import in");
    fs::create_directories(game);
    const std::string levels = Utf8(CustomLevelsDir(user));

    // The name alone decides, whatever the files hold: an unreadable payload is never looked at.
    WriteTree(in / "Cloning Facility", Ready("", "alpha"));
    WriteTree(in / "Stone Pass", {{"junk.scn", "not a scene"}});
    WriteTree(in / "Harmless", Ready("TI~levels/data/", "alpha"));
    WriteTree(in / "Plain", Ready("", "alpha") + Files{{"data/TI~MegaJungle.scn", "not read"}});
    WriteTree(in / "Mod", Ready("data/", "beta") + Files{{"Site C/readme.txt", "synthetic"}});
    for (const char* folder : {"Cloning Facility", "Stone Pass", "Harmless", "Plain", "Mod"}) {
        const ImportResult result = ImportLevelFolder(in / folder, user, {}, {}, game);
        CHECK(!result.ok() && result.status == ImportStatus::kExcluded && result.package.empty() && result.files == 0 && result.levels == 0);
        CHECK(std::string(ImportStatusTitle(result.status)) == "Not Supported" && ImportNotice(result.status).title == "Not Supported" && ImportNotice(result.status).reason.empty() && !ImportNotice(result.status).failed);
    }
    WriteZip(in / "Return-to-Jurassic-Park.zip", Ready("", "alpha"), 0);
    WriteZip(in / "Inner.zip", Ready("", "alpha") + Files{{"TI~ClnFcty.scn", "not read"}}, 0);
    for (const char* archive : {"Return-to-Jurassic-Park.zip", "Inner.zip"}) {
        const ImportResult result = ImportLevelArchive(in / archive, user, {}, {}, game);
        CHECK(!result.ok() && result.status == ImportStatus::kExcluded && result.package.empty());
    }
    CHECK(!fs::exists(levels) || fs::is_empty(levels));
    CHECK(fs::exists(in / "Cloning Facility" / "alpha.scn") && fs::exists(in / "Return-to-Jurassic-Park.zip") && fs::exists(in / "Stone Pass" / "junk.scn"));

    // The analysis a drag-and-drop shows says the same without writing anything.
    const AnalysisResult analysed = AnalyzeLevelSource(in / "Cloning Facility", game);
    CHECK(analysed.import.status == ImportStatus::kExcluded && analysed.scenes.empty() && analysed.report.empty());
    const AnalysisResult archived = AnalyzeLevelSource(in / "Return-to-Jurassic-Park.zip", game);
    CHECK(archived.import.status == ImportStatus::kExcluded && archived.sha256.empty() && archived.bytes == 0);

    // Names that only look alike, and levels that merely credit another author, import as always.
    WriteTree(in / "Stone Passage", Ready("", "beta"));
    WriteTree(in / "TI~alpha", Ready("", "gamma"));
    WriteTree(in / "Lost Jungle 2", Ready("", "delta"));
    const std::pair<const char*, const char*> similar[] = {{"Stone Passage", "beta.scn"}, {"TI~alpha", "gamma.scn"}, {"Lost Jungle 2", "delta.scn"}};
    for (const auto& [folder, scene] : similar) {
        const ImportResult result = ImportLevelFolder(in / folder, user, {}, {}, game);
        CHECK(result.ok() && result.levels == 1);
        CHECK(CheckBeforePlay(user, game, result.package, scene).ok);
    }
}

void TestLinks() {
    const fs::path user = Fresh("link user"), game = Fresh("link game") / "versions" / "en" / "data", library = Fresh("link library");
    fs::create_directories(game);
    WriteTree(library / "Stone Pass", Ready("", "alpha"));
    const LinkResult excluded = LinkLevelFolder(library / "Stone Pass", user, {}, {}, game);
    CHECK(!excluded.ok() && excluded.status == ImportStatus::kExcluded && excluded.linked.empty());
    CHECK(LinkNotice(excluded.status).title == "Not Supported" && LinkNotice(excluded.status).reason.empty() && !LinkNotice(excluded.status).failed);
    CHECK(!fs::exists(CustomLevelsDir(user)) || fs::is_empty(CustomLevelsDir(user)));
    WriteTree(library / "Fine", Ready("", "beta"));
    CHECK(LinkLevelFolder(library / "Fine", user, {}, {}, game).ok());
    CHECK(fs::exists(library / "Stone Pass" / "alpha.scn"));
}

// A package installed before the policy, with its record saying READY: shown as Not Supported, never started, its files kept.
void TestInstalled() {
    const fs::path user = Fresh("installed user"), game = Fresh("installed game") / "versions" / "en" / "data", in = Fresh("installed in");
    fs::create_directories(game);
    WriteTree(in / "Neutral", Ready("", "good") + Limited("", "odd"));
    const ImportResult imported = ImportLevelFolder(in / "Neutral", user, {}, {}, game);
    CHECK(imported.ok() && imported.levels == 1 && imported.limited == 1);
    const std::string id = imported.package;
    const std::vector<LevelPackage> before = ListLevelPackages(user, game);
    const LevelPackage* ready = Listed(before, id);
    CHECK(ready && !ready->excluded && ready->scenes.size() == 2 && CheckBeforePlay(user, game, id, "good.scn").ok);
    const PlayCheck asked = CheckBeforePlay(user, game, id, "odd.scn");
    CHECK(asked.needs_consent && !asked.keys.empty());
    const PlayConsent consent{asked.keys};
    CHECK(CheckBeforePlay(user, game, id, "odd.scn", &consent).ok);

    const fs::path folder = CustomLevelsDir(user) / "Cloning-Facility";
    CHECK(Renamed(CustomLevelsDir(user) / id, folder));
    const std::vector<LevelPackage> after = ListLevelPackages(user, game);
    const LevelPackage* hidden = Listed(after, "Cloning-Facility");
    CHECK(hidden && hidden->excluded && hidden->levels().empty());
    const std::vector<LevelRow> rows = SortedRows(after, LevelSort::kNameUp);
    CHECK(rows.size() == 1 && rows[0].package->excluded);
    for (const char* scene : {"good.scn", "odd.scn"}) {
        const PlayCheck check = CheckBeforePlay(user, game, "Cloning-Facility", scene);
        CHECK(!check.ok && !check.needs_consent && !check.experimental && check.reason == ImportStatus::kExcluded && check.authorized.empty());
        const PlayCheck forced = CheckBeforePlay(user, game, "Cloning-Facility", scene, &consent);
        CHECK(!forced.ok && !forced.needs_consent && !forced.experimental && forced.reason == ImportStatus::kExcluded);
    }
    std::string error;
    CHECK(!Activates(user, "Cloning-Facility", "good.scn", &error) && error.find("Not Supported") == 0);
    jpt_custom_level_request_t request{};
    std::snprintf(request.package, sizeof request.package, "Cloning-Facility");
    std::snprintf(request.scene, sizeof request.scene, "odd.scn");
    request.experimental = 1;
    std::snprintf(request.authorized, sizeof request.authorized, "odd.scn");
    char text[256] = "";
    CHECK(!jpt_custom_level_activate(Utf8(user).c_str(), &request, text, sizeof text) && !jpt_custom_level_active());
    CHECK(fs::exists(folder / "good.scn") && fs::exists(folder / "odd.scn") && fs::exists(folder / "good.grf"));

    // The same files under a neutral id are as playable as before: only the name was decided.
    CHECK(Renamed(folder, CustomLevelsDir(user) / "Neutral"));
    const std::vector<LevelPackage> restored = ListLevelPackages(user, game);
    CHECK(Listed(restored, "Neutral") && !Listed(restored, "Neutral")->excluded && CheckBeforePlay(user, game, "Neutral", "good.scn").ok);
}

// A package whose id says nothing but whose scene or folder carries an excluded name: found by the scenes' paths.
void TestSceneNames() {
    const fs::path user = Fresh("scene user"), game = Fresh("scene game") / "versions" / "en" / "data";
    fs::create_directories(game);
    const fs::path levels = CustomLevelsDir(user);
    WriteTree(levels / "Neutral-A", Ready("", "TI~StonePass"));
    WriteTree(levels / "Neutral-B", Ready("TI~levels/data/", "alpha"));
    WriteTree(levels / "Neutral-C", Ready("", "plain"));
    const std::vector<LevelPackage> packages = ListLevelPackages(user, game);
    for (const char* id : {"Neutral-A", "Neutral-B"}) {
        const LevelPackage* package = Listed(packages, id);
        CHECK(package && package->excluded && !package->scenes.empty());
        for (const LevelScene& scene : package ? package->scenes : std::vector<LevelScene>{}) {
            const RowActions actions = ActionsOf(&scene, false);
            CHECK(scene.excluded && !scene.launchable() && std::string(LevelStatusText(scene)) == "Not Supported" && scene.compatibility() == JPT_COMPAT_INVALID);
            CHECK(!actions.play && !actions.play_anyway && !actions.readme && !actions.report && ReasonsOf(scene).empty());
            CHECK(!CheckBeforePlay(user, game, id, scene.path).ok && !CheckBeforePlay(user, game, id, scene.path).needs_consent);
        }
    }
    std::string error;
    CHECK(!Activates(user, "Neutral-A", "TI~StonePass.scn", &error) && error.find("Not Supported") == 0);
    const LevelPackage* plain = Listed(packages, "Neutral-C");
    CHECK(plain && !plain->excluded && plain->scenes.size() == 1 && plain->scenes[0].playable() && Activates(user, "Neutral-C", "plain.scn"));
}

} // namespace

void RunExclusionTests(const fs::path& scratch, int& checks, int& failures) {
    g_scratch = scratch / "exclusion";
    std::error_code ec;
    fs::create_directories(g_scratch, ec);
    if (!InScratch(g_scratch / "x")) {
        std::printf("FAIL exclusion tests: the scratch folder %s is not below the temporary folder\n", Utf8(g_scratch).c_str());
        ++failures;
        return;
    }
    TestNames();
    TestImports();
    TestLinks();
    TestInstalled();
    TestSceneNames();
    jpt_custom_level_deactivate();
    checks += g_checks;
    failures += g_failures;
}
