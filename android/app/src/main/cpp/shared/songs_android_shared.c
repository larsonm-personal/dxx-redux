/* Shared Android music controls for d1/main/songs.c and d2/main/songs.c. */

#include <stdio.h>

#include "config.h"
#include "music_track_json.h"
#include "rbaudio.h"
#include "songs.h"
#include "timer.h"
#include "track_names.h"
#ifdef USE_SDLMIXER
#include "jukebox.h"
#endif

#include "songs_android_shared.h"

extern int Song_playing;
extern bim_song_info *BIMSongs;
extern int Num_bim_songs;

static int Android_music_prefer_mission_soundtrack = 1;

int android_music_redbook_track_for_ordinal(int first, int last, int ordinal)
{
	int audio_count = 0;
	int i;

	if (first < 1)
		first = 1;
	if (last > RBAGetNumberOfTracks())
		last = RBAGetNumberOfTracks();
	for (i = first; i <= last; i++)
		if (RBAIsAudioTrack(i))
			audio_count++;
	if (audio_count == 0)
		return 0;

	ordinal %= audio_count;
	if (ordinal < 0)
		ordinal += audio_count;
	for (i = first; i <= last; i++) {
		if (!RBAIsAudioTrack(i))
			continue;
		if (ordinal-- == 0)
			return i;
	}
	return 0;
}

int android_music_redbook_track_offset(int first, int last, int current, int offset)
{
	int ordinal = 0;
	int i;

	for (i = first; i <= last; i++) {
		if (!RBAIsAudioTrack(i))
			continue;
		if (i == current)
			return android_music_redbook_track_for_ordinal(first, last, ordinal + offset);
		ordinal++;
	}
	return android_music_redbook_track_for_ordinal(first, last, offset < 0 ? -1 : 0);
}

void android_music_set_prefer_mission_soundtrack(int enabled)
{
	Android_music_prefer_mission_soundtrack = enabled ? 1 : 0;
}

int android_music_get_prefer_mission_soundtrack(void)
{
	return Android_music_prefer_mission_soundtrack;
}

static void redbook_resume_programmed_song(void)
{
	int programmed_song = Song_playing;

	if (GameCfg.MusicType != MUSIC_TYPE_REDBOOK || programmed_song < 0)
		return;

	stop_time();
	Song_playing = -1;
	if (programmed_song >= SONG_FIRST_LEVEL_SONG)
		songs_play_level_song(programmed_song - SONG_FIRST_LEVEL_SONG + 1, 0);
	else
		songs_play_song(programmed_song, 1);
	start_time();
}

static int redbook_play_track_with_resume(int track)
{
	if (!RBAEnabled() || !RBAIsAudioTrack(track))
		return 0;
	if (RBAPlayTracks(track, track, redbook_resume_programmed_song)) {
		track_overlay_notify(track, 0, RBAGetDiscID());
		return 1;
	}
	return 0;
}

static int songs_step_track(int direction)
{
	switch (GameCfg.MusicType) {
		case MUSIC_TYPE_BUILTIN: {
			int track = Song_playing;
			if (track < SONG_FIRST_LEVEL_SONG || track >= Num_bim_songs)
				return songs_play_specific_track(SONG_FIRST_LEVEL_SONG);
			track += direction;
			if (track < SONG_FIRST_LEVEL_SONG)
				track = Num_bim_songs - 1;
			else if (track >= Num_bim_songs)
				track = SONG_FIRST_LEVEL_SONG;
			return songs_play_specific_track(track);
		}
		case MUSIC_TYPE_REDBOOK: {
			int track = RBAFindAdjacentAudioTrack(RBAGetTrackNum(), direction);
			// The CD controls return the selected track number on success.
			return track && redbook_play_track_with_resume(track) ? track : 0;
		}
#ifdef USE_SDLMIXER
		case MUSIC_TYPE_CUSTOM: {
			const int count = GameCfg.CMLevelMusicTrack[1];
			const int current = GameCfg.CMLevelMusicTrack[0];
			if (count <= 0)
				return 0;
			if (direction > 0)
				return songs_play_specific_track(current < 0 || current >= count - 1 ? 0 : current + 1);
			return songs_play_specific_track(current <= 0 || current >= count ? count - 1 : current - 1);
		}
#endif
		default:
			return 0;
	}
}

int songs_next_track(void)
{
	return songs_step_track(1);
}

int songs_prev_track(void)
{
	return songs_step_track(-1);
}

int songs_play_specific_track(int track)
{
	switch (GameCfg.MusicType) {
		case MUSIC_TYPE_BUILTIN:
			if (track < SONG_FIRST_LEVEL_SONG || track >= Num_bim_songs)
				return 0;
			if (songs_play_file(BIMSongs[track].filename, 1, NULL)) {
				Song_playing = track;
				track_overlay_notify_mission_music(BIMSongs[track].filename, track);
				return 1;
			}
			return 0;

		case MUSIC_TYPE_REDBOOK:
			return redbook_play_track_with_resume(track);

#ifdef USE_SDLMIXER
		case MUSIC_TYPE_CUSTOM: {
			if (!jukebox_is_loaded() || track < 0 || track >= GameCfg.CMLevelMusicTrack[1])
				return 0;
			// jukebox_play reads the selection directly from GameCfg
			const int previous = GameCfg.CMLevelMusicTrack[0];
			GameCfg.CMLevelMusicTrack[0] = track;
			if (jukebox_play())
				return 1;
			GameCfg.CMLevelMusicTrack[0] = previous;
			return 0;
		}
#endif
		default:
			return 0;
	}
}

static const char *builtin_track_name(int track)
{
	const char *filename = BIMSongs[track].filename;
	const char *name = mission_music_names_lookup(filename);
	return name && name[0] ? name : filename;
}

int songs_get_track_info(int *out_type, int *out_track, int *out_total,
                         char *out_name, int name_size)
{
	if (!out_type || !out_track || !out_total || !out_name || name_size <= 0)
		return -1;
	*out_type = GameCfg.MusicType;
	*out_name = '\0';

	switch (GameCfg.MusicType) {
		case MUSIC_TYPE_BUILTIN:
			if (Song_playing < SONG_FIRST_LEVEL_SONG || Song_playing >= Num_bim_songs)
				return -1;
			*out_track = Song_playing;
			*out_total = Num_bim_songs - SONG_FIRST_LEVEL_SONG;
			snprintf(out_name, name_size, "%s", builtin_track_name(Song_playing));
			return 0;

		case MUSIC_TYPE_REDBOOK: {
			if (RBAGetCurrentTrackInfo(out_track, out_name, name_size, NULL) != 0)
				return -1;
			*out_total = RBAGetNumberOfTracks();
			return 0;
		}

#ifdef USE_SDLMIXER
		case MUSIC_TYPE_CUSTOM: {
			const int current = GameCfg.CMLevelMusicTrack[0];
			const int count = GameCfg.CMLevelMusicTrack[1];
			if (!jukebox_is_loaded() || current < 0 || current >= count)
				return -1;
			*out_track = current;
			*out_total = count;
			const char *file = jukebox_current();
			if (file) {
				const char *name = jukebox_names_lookup(file);
				snprintf(out_name, name_size, "%s", name && name[0] ? name : file);
			}
			return 0;
		}
#endif
		default:
			return -1;
	}
}

int songs_get_track_list(char *buf, size_t buf_size)
{
	music_track_json_writer writer;
	int i;

	music_track_json_begin(&writer, buf, buf_size);

	switch (GameCfg.MusicType) {
		case MUSIC_TYPE_BUILTIN:
			for (i = SONG_FIRST_LEVEL_SONG; i < Num_bim_songs; ++i)
				music_track_json_add(&writer, i, builtin_track_name(i));
			break;
		case MUSIC_TYPE_REDBOOK: {
			int total = RBAGetNumberOfTracks();
			for (i = 1; i <= total; i++) {
				const char *name;
				if (!RBAIsAudioTrack(i))
					continue;
				name = RBAGetTrackName(i);
				music_track_json_add(&writer, i, name);
			}
			break;
		}
#ifdef USE_SDLMIXER
		case MUSIC_TYPE_CUSTOM: {
			int n = jukebox_numtracks();
			for (i = 0; i < n; i++) {
				const char *name = jukebox_get_track_name(i);
				music_track_json_add(&writer, i, name);
			}
			break;
		}
#endif
	}

	return music_track_json_finish(&writer);
}
