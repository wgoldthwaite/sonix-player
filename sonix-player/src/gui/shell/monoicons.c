#include "monoicons.h"

#include <stddef.h>

#include "src/gui/shell/icons.h"

extern const lv_image_dsc_t mono_battery_1, mono_battery_2, mono_battery_3, mono_battery_4, mono_battery_5,
	mono_battery_6, mono_battery_7, mono_battery_8, mono_battery_9, mono_battery_10;

const lv_image_dsc_t *const mono_battery[10] = {
	&mono_battery_1, &mono_battery_2, &mono_battery_3, &mono_battery_4, &mono_battery_5,
	&mono_battery_6, &mono_battery_7, &mono_battery_8, &mono_battery_9, &mono_battery_10,
};

// Picked for the drawing, not the name: Rockbox has no icon for a podcast, so
// it gets the speech bubble; an artist gets the microphone.
static const struct {
	const lv_image_dsc_t *tile;
	const lv_image_dsc_t *mono;
} MAP[] = {
	// The main menu.
	{&icon_menu_music, &mono_icon_playback_menu},
	{&icon_menu_streaming, &mono_icon_radio_screen},
	{&icon_menu_wireless, &mono_icon_remote_display_menu},
	{&icon_menu_audiobooks, &mono_icon_bookmark},
	{&icon_menu_more, &mono_icon_plugin},
	{&icon_menu_settings, &mono_icon_general_settings_menu},
	// Music.
	{&icon_menu_album, &mono_icon_audio},
	{&icon_menu_artist, &mono_icon_recording},
	{&icon_menu_album_artist, &mono_icon_recording},
	{&icon_menu_all, &mono_icon_playback_menu},
	{&icon_menu_explorer, &mono_icon_folder},
	{&icon_menu_favourites, &mono_icon_bookmark},
	{&icon_menu_genre, &mono_icon_eq},
	{&icon_menu_most_played, &mono_icon_queued},
	{&icon_menu_year, &mono_icon_menu_functioncall},
	{&icon_menu_playlist, &mono_icon_playlist},
	// Streaming.
	{&icon_menu_podcast, &mono_icon_voice},
	{&icon_menu_qobuz, &mono_icon_audio},
	{&icon_menu_radio, &mono_icon_radio_screen},
	{&icon_menu_tidal, &mono_icon_audio},
	// Wireless.
	{&icon_menu_airplay, &mono_icon_display_menu},
	{&icon_menu_bluetooth, &mono_icon_remote_display_menu},
	{&icon_menu_dlna, &mono_icon_display_menu},
	{&icon_menu_sonixlink, &mono_icon_remote_display_menu},
	{&icon_menu_wifi_transfer, &mono_icon_moving},
	{&icon_menu_wifi_settings, &mono_icon_radio_screen},
	// Audiobooks.
	{&icon_menu_audiobook_author, &mono_icon_recording},
	{&icon_menu_audiobook_continue, &mono_icon_cursor},
	{&icon_menu_audiobook_library, &mono_icon_file_view_menu},
	{&icon_menu_audiobook_series, &mono_icon_submenu},
	// More.
	{&icon_menu_books, &mono_icon_bookmark},
	{&icon_menu_dac, &mono_icon_eq},
	{&icon_menu_file_explorer, &mono_icon_folder},
	{&icon_menu_flappy_bird, &mono_icon_plugin},
	{&icon_menu_gearboy, &mono_icon_system_menu},
	{&icon_menu_metronome, &mono_icon_menu_setting},
};

const lv_image_dsc_t *monoicons_for(const lv_image_dsc_t *tile_icon) {
	for (size_t i = 0; i < sizeof(MAP) / sizeof(MAP[0]); i++) {
		if (MAP[i].tile == tile_icon) {
			return MAP[i].mono;
		}
	}
	return &mono_icon_submenu;
}
