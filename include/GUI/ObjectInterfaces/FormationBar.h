#ifndef DUNECITY_FORMATION_BAR_H
#define DUNECITY_FORMATION_BAR_H

#include <FormationPlanner.h>
#include <Game.h>
#include <globals.h>
#include <GUI/StaticContainer.h>
#include <GUI/SymbolButton.h>
#include <GUI/ObjectInterfaces/UnitCommandTooltips.h>

#include <algorithm>
#include <array>
#include <vector>

/**
    The unit panel's formation choice (docs/formations.md): Off, Box, Pincer, Column,
    Staggered and Echelon (FormationPlanner::kShapes) as one row of small buttons, the current choice held down. Shown while two or more
    of the local house's ground units are selected; a shape forms the selected units up in it
    where they stand, and every choice applies to the next move, attack-move or patrol order
    (Game::chooseFormation) and is persisted like Ctrl+F.
*/
class FormationBar : public StaticContainer {
public:
    static constexpr int kChoices = 1 + FormationPlanner::kShapeCount;
    static constexpr int kWidth = 110;  ///< The unit panel's inner width: a wider row is cut off
    static constexpr int kGap = 1;
    static constexpr int kPitch = (kWidth + kGap) / kChoices;
    static constexpr int kButtonWidth = kPitch - kGap;
    static constexpr int kButtonHeight = 20;

    FormationBar() {
        enableResizing(true, false);
        for(int choice = 0; choice < kChoices; ++choice) {
            SymbolButton& button = buttons[choice];
            button.setSymbol(sdl2::surface_ptr{createIcon(choice)});
            button.setToggleButton(true);
            button.setTooltipText(UnitCommandTooltips::formationChoice(choice));
            button.setOnClick([choice]() {
                currentGame->chooseFormation(choice > 0, choice > 0 ? static_cast<int>(FormationPlanner::shapeAt(choice - 1))
                                                                  : settings.general.formationShape);
            });
            addWidget(&button, Point(choice * kPitch, 0), Point(kButtonWidth, kButtonHeight));
        }
    }

    /// The choice in effect: 0 for off, otherwise 1 + the FormationPlanner::Shape.
    static int currentChoice() {
        return settings.general.formationMoves
            ? 1 + FormationPlanner::positionOf(FormationPlanner::shapeFromId(settings.general.formationShape)) : 0;
    }

    Point getMinimumSize() const override {
        return Point(kWidth, shown ? kButtonHeight + 2 : 0);
    }

    /// Shows or hides the row and holds down the current choice.
    void refresh(bool show) {
        const int current = currentChoice();
        for(int choice = 0; choice < kChoices; ++choice) buttons[choice].setToggleState(choice == current);
        setVisible(show);
        if(show != shown) {
            shown = show;
            resize(std::max(getMinimumSize().x, getSize().x), getMinimumSize().y);
            resizeAll();
        }
    }

private:
    /// The dots of a choice's symbol (the size of its button, the formation seen from above, its front at the top).
    static std::vector<SDL_Point> iconDots(int choice) {
        if(choice <= 0) return {{2,3},{9,1},{5,7},{11,9},{2,13},{8,14}};                     // off: scattered
        switch(FormationPlanner::shapeAt(choice - 1)) {
            case FormationPlanner::Shape::Pincer:    return {{1,2},{1,7},{1,12},{12,2},{12,7},{12,12}};
            case FormationPlanner::Shape::Column:    return {{4,1},{9,1},{4,6},{9,6},{4,11},{9,11},{4,16},{9,16}};
            case FormationPlanner::Shape::Staggered: return {{1,2},{7,2},{13,2},{4,9},{10,9},{1,16},{7,16},{13,16}};
            case FormationPlanner::Shape::Echelon:   return {{0,2},{3,5},{6,8},{9,11},{12,14}};
            case FormationPlanner::Shape::Box:
            default:                                 return {{2,4},{7,4},{12,4},{2,9},{7,9},{12,9},{2,14},{7,14},{12,14}};
        }
    }

    static SDL_Surface* createIcon(int choice) {
        SDL_Surface* icon = SDL_CreateRGBSurfaceWithFormat(0, kButtonWidth, kButtonHeight, 32, SDL_PIXELFORMAT_RGBA32);
        if(icon == nullptr) return nullptr;
        SDL_FillRect(icon, nullptr, SDL_MapRGBA(icon->format, 0, 0, 0, 0));
        for(const SDL_Point& dot : iconDots(choice)) {
            const SDL_Rect shadow{dot.x, dot.y, 4, 4};
            SDL_FillRect(icon, &shadow, SDL_MapRGBA(icon->format, 20, 16, 10, 200));
            const SDL_Rect body{dot.x, dot.y, 3, 3};
            SDL_FillRect(icon, &body, SDL_MapRGBA(icon->format, 250, 248, 240, 255));
        }
        SDL_SetSurfaceBlendMode(icon, SDL_BLENDMODE_BLEND);
        return icon;
    }

    std::array<SymbolButton, kChoices> buttons;
    bool shown = true;
};

#endif
