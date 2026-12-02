// Diagnostic-only main-menu entry, compiled against the simulator's real objects.
#include <fstream>

static int runIosQuitProbe() {
    const std::string mode = std::getenv("IOS_QUIT_PROBE_MODE");
    const std::string output = std::getenv("IOS_QUIT_PROBE_OUT");
    const auto require = [](bool condition, const char* message) {
        if(!condition) throw std::runtime_error(message);
    };
    MainMenu menu;
    require(menu.quitButton.getParent() == nullptr, "iOS QUIT remains in menu/navigation");
    TextButton* buttons[]{&menu.onlineButton, &menu.campaignButton, &menu.duneCityCampaignButton,
        &menu.customButton, &menu.randomSkirmishButton, &menu.civWarsButton, &menu.loadButton,
        &menu.optionsButton, &menu.editorsButton, &menu.modesButton};
    int bottom = 0;
    for(auto* button : buttons) {
        const auto position = menu.windowWidget.getWidgetPosition(button);
        require(button->isVisible() && button->getParent() != nullptr && position.y >= bottom,
                "iOS menu destination hidden or overlapping");
        bottom = position.y + button->getSize().y;
        require(bottom < menu.getSize().y - 24, "iOS menu destination clipped");
    }
    if(mode == "quit") {
        OptionsMenu options;
        options.showWatermarkCheckbox.setChecked(!settings.video.showWatermark);
        options.onOptionsOK();
        std::ofstream(output + "/expected-setting.txt") << settings.video.showWatermark;
    } else {
        bool expected = false;
        std::ifstream(output + "/expected-setting.txt") >> expected;
        require(settings.video.showWatermark == expected, "Settings lost across process exit/relaunch");
    }
    // No modal first-launch tip should obscure this menu/layout capture.
    menu.bFirstLaunchPromptChecked = true;
    std::ofstream(output + "/" + mode + "-ready.txt") << "menu ready\n";
    // Exercise the actual SDL_QUIT -> MenuBase -> main cleanup path, not a
    // diagnostic exit. The host captures the displayed menu before this fires.
    const auto timer = SDL_AddTimer(5000, [](Uint32, void*) -> Uint32 {
        SDL_Event event{};
        event.type = SDL_QUIT;
        SDL_PushEvent(&event);
        return 0;
    }, nullptr);
    require(timer != 0, "Quit event timer failed");
    const int result = menu.showMenu();
    SDL_RemoveTimer(timer);
    std::ofstream(output + "/" + mode + "-returned.txt") << result;
    if(mode == "fatal") throw std::runtime_error("Intentional iOS fatal-exit regression probe");
    return result;
}
