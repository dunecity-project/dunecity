// SPDX-License-Identifier: GPL-2.0-or-later
#include <GUI/dune/AchievementsWindow.h>
#include <Achievements/AchievementManager.h>
#include <FileClasses/TextManager.h>
#include <globals.h>
#include <algorithm>
#include <sstream>

AchievementsWindow::AchievementsWindow()
 : Window(0,0,std::min(740,getRendererWidth()-24),std::min(500,getRendererHeight()-24)) {
    setCurrentPosition((getRendererWidth()-getSize().x)/2,(getRendererHeight()-getSize().y)/2,getSize().x,getSize().y);
    setWindowWidget(&contents);
    caption.setAlignment(Alignment_HCenter);
    contents.addWidget(&caption,Point(16,10),Point(getSize().x-32,30));
    text.setTextFontSize(14);
    text.setAlignment(Alignment_Left);
    contents.addWidget(&text,Point(18,48),Point(getSize().x-36,getSize().y-112));
    achievementButton.setText(_("Achievements"));
    achievementButton.setOnClick([this]{showAchievements();});
    contents.addWidget(&achievementButton,Point(18,getSize().y-45),Point(135,26));
    statisticsButton.setText(_("Statistics"));
    statisticsButton.setOnClick([this]{showStatistics();});
    contents.addWidget(&statisticsButton,Point(165,getSize().y-45),Point(135,26));
    closeButton.setText(_("Close"));
    closeButton.setOnClick([this]{if(auto* parent=dynamic_cast<Window*>(getParent()))parent->closeChildWindow();});
    contents.addWidget(&closeButton,Point(getSize().x-143,getSize().y-45),Point(125,26));
    showAchievements();
}
void AchievementsWindow::showAchievements(){
    auto& manager=achievements::AchievementManager::instance();std::ostringstream out;unsigned count=0;
    if(manager.completed()) out<<_("GAME 100% COMPLETE — All achievements unlocked!")<<"\n\n";
    for(const auto& a:manager.definitions()){
        const bool unlocked=manager.unlocked(a.id);count+=unlocked;
        out<<(unlocked?"[OK] ":"[--] ")<<manager.displayName(a)<<"\n";
        out<<manager.displayDescription(a)<<"\n";
        out<<(unlocked?_("Unlocked"):_("Locked"));
        if(!unlocked&&!a.secret&&(a.rule=="Lifetime"||a.rule=="CampaignCount"||a.rule=="CampaignHouse"||a.rule=="ModCampaignCount"||a.rule=="VictoryHouses"))out<<" — "<<manager.progress(a)<<" / "<<a.target;
        out<<"\n\n";
    }
    caption.setText(_("Achievements")+" ("+std::to_string(count)+" / "+std::to_string(manager.definitions().size())+")");
    if(!manager.error().empty())out<<_("Progress could not be saved.")<<"\n"<<manager.error();
    text.setText(out.str());
}
void AchievementsWindow::showStatistics(){
    auto& manager=achievements::AchievementManager::instance();std::ostringstream out;
    const char* keys[]={"GamesWon","GamesLost","SpiceHarvested","UnitsBuilt","UnitsLost","EnemyUnitsDestroyed","EnemyStructuresDestroyed","StructuresBuilt","StructuresSold","CreditsFromSales","StructuresCaptured","SandwormsKilled","InfantryCrushed","SpiceBloomsTriggered","PalaceAbilitiesUsed","FlameTankKills","CoopVictoriesRescued","CoopVictoriesRescuing","PalacesSabotaged"};
    const char* labels[]={N_("Games won"),N_("Games lost"),N_("Spice credits refined"),N_("Units built"),N_("Units lost"),N_("Enemy units destroyed"),N_("Enemy structures destroyed"),N_("Structures built"),N_("Structures sold"),N_("Credits from sales"),N_("Structures captured"),N_("Sandworms killed"),N_("Infantry crushed"),N_("Spice blooms triggered"),N_("Palace abilities used"),N_("Kills with Flame Tanks"),N_("Co-op victories after being eliminated"),N_("Co-op victories for an eliminated ally"),N_("Palaces destroyed by sabotage")};
    for(unsigned i=0;i<sizeof(keys)/sizeof(*keys);++i)out<<_(labels[i])<<" : "<<manager.statistic(keys[i])<<"\n";
    out<<"\n"<<(_("Victories by faction"))<<"\n\n";
    const char* houses[]={"Atreides","Harkonnen","Ordos","Fremen","Sardaukar","Mercenary","Neutral","Rebels","Corruptique","Wildspade","Kleshmersh","Tharpique"};
    for(auto house:houses)out<<_(house)<<" : "<<manager.statistic(std::string("Victories")+house)<<"\n";
    caption.setText(_("Lifetime statistics"));text.setText(out.str());
}
