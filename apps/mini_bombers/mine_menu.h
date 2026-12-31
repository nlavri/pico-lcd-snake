#pragma once

#include "app.h"
#include "mini_bombers_game.h"

enum { MENU_CLOSED, MENU_MAP, MENU_HELP, MENU_CONFIRM, MENU_TNT, MENU_KIT, MENU_LOOT };
typedef struct { uint8_t page, selected; } MineMenu;

AppResult mine_menu_input(MineMenu *menu, const InputEvent *event, int width, int height);
void mine_menu_draw(const MineMenu *menu, DisplaySurface *surface,
    const MiniBombersGame *game, bool iso, bool stalled);
