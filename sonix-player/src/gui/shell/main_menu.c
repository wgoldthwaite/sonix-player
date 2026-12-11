#include "main_menu.h"

#include <stdint.h>

#include "src/gui/library/filespage.h"
#include "src/gui/shell/gridpage.h"
#include "src/gui/shell/gui.h"
#include "src/gui/shell/icons.h"
#include "src/gui/library/music.h"
#include "src/gui/settings/settings.h"
#include "src/gui/wireless/wireless.h"
#include "src/gui/shell/switcher.h"

#include "lvgl/lvgl.h"

lv_obj_t *main_menu_screen;

void main_menu_init(gui_config_t *cfg) {
	// Cut down to what this player is used for: the music, the card's files,
	// the wireless outputs and the settings. Streaming, Audiobooks and the
	// More page (the DAC, the games, the books, the metronome) are still
	// built, only not offered; the file browser, the one thing on More still
	// wanted, comes up here instead, as Files does on Rockbox's main menu.
	// Music opens with the card out or at a computer, and says so on its page.
	const grid_entry_t entries[] = {
		{"music", &icon_menu_music, &music_screen},
		// An action: the listing is read when the page is entered.
		{"file_explorer", &icon_menu_file_explorer, NULL, filespage_open},
		{"wireless", &icon_menu_wireless, &wireless_screen},
		{"settings", &icon_menu_settings, &settings_screen},
	};

	gridpage_build(main_menu_screen, cfg, entries, (int)(sizeof(entries) / sizeof(entries[0])), 2, 3, false);
}
