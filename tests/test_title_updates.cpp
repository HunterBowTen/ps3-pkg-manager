#include <string>
#include <vector>

#include "store/installer.h"
#include "store/updater.h"
#include "test.h"

using store::updater::TitlePatch;

TEST(title_patch_list_reads_every_package_oldest_first) {
    const std::string xml =
        "<?xml version='1.0' encoding='UTF-8'?>\n"
        "<titlepatch status=\"alive\" titleid=\"BLES01807\"><tag name=\"BLES01807_T29\" popup=\"true\">"
        "<package version=\"01.07\" size=\"44487840\" sha1sum=\"e5134595\" "
        "url=\"http://b0.ww.np.dl.playstation.net/tppkg/np/BLES01807/x/EP1004-BLES01807_00-GTAVTITLEUPDATER-A0107-V0100-PE.pkg\" "
        "ps3_system_ver=\"04.3000\"/>"
        "<package version='01.06' size='77372384' sha1sum='0a0de1a9' "
        "url='http://b0.ww.np.dl.playstation.net/tppkg/np/BLES01807/x/EP1004-BLES01807_00-GTAVTITLEUPDATER-A0106-V0100-PE.pkg' "
        "ps3_system_ver='04.3000'><paramsfo><TITLE>Game</TITLE></paramsfo></package>"
        "<package version=\"01.08\" size=\"1\" url=\"not a link\"/>"
        "</tag></titlepatch>";
    std::vector<TitlePatch> patches;
    CHECK(store::updater::parse_title_patches(xml, "BLES01807", patches));
    CHECK(patches.size() == 2);
    CHECK(patches[0].version == "01.06" && patches[0].size == 77372384 && patches[0].sha1 == "0a0de1a9");
    CHECK(patches[1].version == "01.07" && patches[1].system_version == "04.3000");
    CHECK(store::updater::newer_patches(patches, "01.06").size() == 1);
    CHECK(store::updater::newer_patches(patches, "01.07").empty());
    CHECK(store::updater::newer_patches(patches, "").size() == 2);
    CHECK(store::updater::newer_patches(patches, "01.00").size() == 2);

    store::Item game;
    game.title_id = "BLES01807";
    game.name = "A game";
    const store::Item update = store::updater::title_patch_item(game, patches[1]);
    CHECK(update.category == store::Category::Updates);
    CHECK(update.content_id == "EP1004-BLES01807_00-GTAVTITLEUPDATER");
    CHECK(update.version == "01.07" && update.size == 44487840 && update.title_id == "BLES01807");
    CHECK(update.name == "A game v01.07");
    CHECK(store::package_file_name(update) != store::package_file_name(game));
}

TEST(title_patch_list_empty_or_foreign_answers) {
    std::vector<TitlePatch> patches;
    CHECK(store::updater::parse_title_patches("", "BLUS30443", patches));
    CHECK(patches.empty());
    CHECK(!store::updater::parse_title_patches("<html>Access Denied</html>", "BLUS30443", patches));
    CHECK(!store::updater::parse_title_patches("<titlepatch titleid=\"BLES00001\"></titlepatch>", "BLUS30443", patches));
    CHECK(store::updater::title_patch_list_url("BLUS30443") ==
          "https://a0.ww.np.dl.playstation.net/tpl/np/BLUS30443/BLUS30443-ver.xml");
    const auto bad = store::updater::check_title_patches("../x");
    CHECK(!bad.ok && !bad.problem.empty());
}
