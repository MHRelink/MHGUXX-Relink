// Host-only persistence regression test. No game files or live save are used.
// clang -Iruntime tests/test_settings.c runtime/config.c runtime/config_store.c -lSDL3 -o test-settings.exe
#include "config.h"
#include "hle/input.h"
#include "menu_confirm.h"
#include "settings_locale.h"
#include "touch_combo.h"
#include <SDL3/SDL.h>
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define set_env(key, value) _putenv_s(key, value)
#else
#define set_env(key, value) setenv(key, value, 1)
#endif

volatile uint64_t g_present_count;  // (runtime/ui.c's frame counter: config.c's model previews read it)

static char *read_file(const char *path) {
    FILE *f = fopen(path, "rb"); assert(f);
    fseek(f, 0, SEEK_END); long size = ftell(f); rewind(f);
    char *text = malloc(size + 1); assert(text);
    assert(fread(text, 1, size, f) == (size_t)size); text[size] = 0;
    fclose(f); return text;
}
int main(int argc, char **argv) {
    assert(argc == 2);
    const char *path = argv[1];
    FILE *f = fopen(path, "wb"); assert(f);
    fputs("; Keep this comment\r\n[Display]\r\nMode = Borderless Window\r\nResolution = Desktop\r\nRenderResolution = Auto\r\n"
          "AspectRatio = 21:9\r\nFOV = 1.1 ; camera comment\r\n"
          "[Performance]\r\nFPS = 60\r\nFrameRate = 60\r\n[Monster HP]\r\nQuest101 = 0.6\r\nQuest102 = 1, 2, 3, 4\r\n"
          "[Upscaler]\r\nUpscaler = FSR4\r\nMethod = SGSR2\r\n"  // (FSR 4's old line is ignored and kept like any unknown line)
          "[Future section]\r\nFutureOption = preserve-me", f);
    fclose(f);
    set_env("MHGU_CONFIG", path);
    set_env("MHGU_ROOM_TYPE", "");
    set_env("MHGU_WINDOW", "900x600");
    set_env("MHGU_FOV", "1.6");
    set_env("MHGU_FRAMERATE", "144.5");
    set_env("MHGU_ACCEPT_MODDED_DAMAGE", "");
    Config initial = g_config;
    config_load();
    Config c = config_editable();
    assert(config_live_room_type() == 0);  // [Multiplayer] RoomType default: Auto
    assert(config_live_allow_live_join() == 1);  // [Multiplayer] AllowLiveJoin default
    assert(config_live_late_join() == 1);  // [Multiplayer] LateJoin default
    assert(!config_live_accept_modded_damage());  // [Multiplayer] AcceptModdedDamage default
    assert(c.width == 0 && c.height == 0 && c.render_w == 0 && c.render_h == 0);
    assert(fabsf(c.fov - 1.1f) < 0.001f);
    assert(g_config.width == 900 && fabsf(g_config.fov - 1.6f) < 0.001f);
    assert(c.hp.quests == 2 && c.language == 0 && c.button_icons == 0);
    assert(!config_restart_required(&c)); // Raw Auto/Desktop survives environment resolution.
    assert(fabsf(config_live_fov()-1.6f)<0.001f && fabsf(config_live_fps()-144.5f)<0.001f);
    Config volume_only=c; volume_only.volume=35;
    char error[256];
    assert(config_save(&volume_only,error,sizeof error));
    assert(fabsf(config_live_fov()-1.6f)<0.001f && fabsf(config_live_fps()-144.5f)<0.001f);
    {   // [Multiplayer] RoomType: Auto by default, an environment override, a hot INI setting and help text
        const ConfigSetting *rs = config_setting("RoomType");
        Config rt = config_defaults();
        assert(rs && !rs->restart);
        assert(config_parse(rs, "NoMods", &rt) && rt.room_type == 1);
        assert(config_parse(rs, "AssistOnly", &rt) && rt.room_type == 1);
        assert(config_parse(rs, "Vanilla", &rt) && rt.room_type == 1);
        assert(config_parse(rs, "Modded", &rt) && rt.room_type == 2);
        assert(!config_parse(rs, "maybe", &rt));
        char room_path[1200];
        snprintf(room_path, sizeof room_path, "%s.room", path);
        remove(room_path);
        FILE *rf = fopen(room_path, "wb"); assert(rf);
        fputs("[Multiplayer]\r\nRoomType = NoMods\r\n", rf); fclose(rf);
        set_env("MHGU_CONFIG", room_path);
        g_config = initial; config_load();
        assert(config_live_room_type() == 1 && config_editable().room_type == 1);
        set_env("MHGU_ROOM_TYPE", "Modded");
        g_config = initial; config_load();
        assert(config_live_room_type() == 2);
        set_env("MHGU_ROOM_TYPE", "");
        g_config = initial; config_load();
        Config rc = config_editable();
        rc.room_type = 2;
        assert(config_save(&rc, error, sizeof error) && config_live_room_type() == 2 &&
               !config_restart_key("RoomType"));
        char room_help[2048];
        assert(config_help("RoomType", room_help, sizeof room_help) && strstr(room_help, "Default: Auto") &&
               strstr(room_help, "NoMods"));
        g_config = initial; config_load();
        assert(config_live_room_type() == 2 && config_editable().room_type == 2);
        remove(room_path);
        set_env("MHGU_CONFIG", path);
        g_config = initial; config_load();
    }
    float camera_before=camera_fovy(0.5f,g_render_aspect);
    c.menu_confirm = MENU_CONFIRM_SOUTH; c.menu_scale = 170; c.forge_scale = 250; c.fps = 120; c.fov = 1.2f; c.volume = 25; c.confirm_exit = 0; c.language = 1; c.button_icons = 2;
    c.fxaa=0; c.msaa=4; c.vsync=0; c.face_buttons=FACE_LABEL; c.background_input=0; c.mouse_sensitivity=2.5f; c.mouse_sensitivity_y=1.5f; c.mouse_invert_y=1; c.mouse_smoothing=0.5f; c.mouse_capture=MOUSE_CAPTURE_HUNT;
    assert(config_save(&c,error,sizeof error) && !config_restart_required(&c));
    assert(config_live_fps()==120 && fabsf(config_live_fov()-1.2f)<0.001f);
    assert(config_live_msaa()==4 && !config_live_vsync() && !config_live_fxaa());
    assert(config_live_face_buttons()==FACE_LABEL && !config_live_background_input());
    assert(config_live_mouse_sensitivity_y()==1.5f && config_live_mouse_invert_y()==1 && config_live_mouse_smoothing()==0.5f && config_live_mouse_capture()==MOUSE_CAPTURE_HUNT);
    assert(config_live_mouse_sensitivity()==2.5f && camera_fovy(0.5f,g_render_aspect)<camera_before);
    assert(camera_fovy(0.5f,g_render_aspect*1.002f)<camera_before && camera_fovy(0.5f,g_render_aspect*1.1f)==0.5f); // (pixel rounding)
    float aspect_was=g_render_aspect; uint32_t size_was[2]={g_render_size[0],g_render_size[1]};
    g_render_aspect=3.57778f, g_render_size[0]=426, g_render_size[1]=118; // (FSR Ultra Performance at 1280x720: 0.9% off)
    assert(camera_fovy(0.5f,426.0f/118.0f)!=0.5f && camera_fovy(0.5f,3.3f)==0.5f);
    g_render_aspect=aspect_was, g_render_size[0]=size_was[0], g_render_size[1]=size_was[1];
    assert(g_config.fps==60 && g_config.fxaa==1 && g_config.face_buttons==FACE_POSITION); // Boot snapshot is immutable.
    c.hp.quest[0] = c.hp.quest[1]; c.hp.quests = 1;
    assert(config_save(&c, error, sizeof error));
    assert(fabsf(config_audio_gain() - 0.25f) < 0.001f && !config_confirm_exit());
    assert(config_language() == 1);
    assert(!config_restart_required(&c));  // Quest overrides are live (config_live_hp), as are the factors.
    HpScale live_hp; config_live_hp(&live_hp);
    assert(live_hp.quests == 1 && live_hp.quest[0].quest == c.hp.quest[0].quest);
    c.hp.scale[2] = 3.5f; c.hp.village = 1.5f; c.village_in_hub = 0;
    assert(config_save(&c, error, sizeof error) && !config_restart_required(&c));
    config_live_hp(&live_hp);
    assert(live_hp.scale[2] == 3.5f && config_live_hp_village() == 1.5f && !config_live_village_in_hub());
    assert(!config_restart_key("1Player") && !config_restart_key("HubHP") && !config_restart_key("VillageQuestsInHub"));
    c.ldn_port = 40123; snprintf(c.ldn_join, sizeof c.ldn_join, "10.0.0.7:40124"); c.sync_small_monsters = 1;
    c.allow_live_join = 0;  // (XTH mid-join: hot, takes effect at Save)
    assert(config_save(&c, error, sizeof error) && !config_restart_required(&c));  // the next hub / search / zone
    char join[256]; config_live_ldn_join(join, sizeof join);
    assert(config_live_ldn_port() == 40123 && !strcmp(join, "10.0.0.7:40124") && config_live_sync_small_monsters());
    assert(!config_live_allow_live_join() && !config_live_late_join() && !config_restart_key("AllowLiveJoin"));
    assert(!config_restart_key("Port") && !config_restart_key("Join") && !config_restart_key("SyncSmallMonsters"));
    c.bonus_content = 0;  // (bonus content at the next open)
    assert(config_save(&c, error, sizeof error) && !config_restart_required(&c));
    assert(!config_live_bonus_content() && !config_restart_key("BonusContent"));
    Config restored=c; restored.hp=initial.hp; // Reconstruct the loaded quest overrides, not compiled defaults.
    restored.hp.quests=2; restored.hp.quest[0].quest=101;
    for(int i=0;i<4;i++) restored.hp.quest[0].scale[i]=0.6f;
    restored.hp.quest[1]=c.hp.quest[0];
    assert(!config_restart_required(&restored));
    assert(!strcmp(settings_text(1, "Language"), "Idioma"));
    assert(!strcmp(settings_text(0, "Language"), "Language"));
    assert(!strcmp(settings_text(4, "Language"), "言語"));
    assert(!strcmp(settings_text(4, "SETTINGS"), "設定"));
    assert(!strcmp(settings_text(5, "Language"), "Langue"));
    assert(!strcmp(settings_text(5, "SETTINGS"), "PARAMÈTRES"));
    assert(!strcmp(settings_text(6, "Language"), "Sprache"));
    assert(!strcmp(settings_text(6, "SETTINGS"), "EINSTELLUNGEN"));
    assert(!strcmp(settings_text(7, "Language"), "Язык"));
    assert(!strcmp(settings_text(7, "SETTINGS"), "НАСТРОЙКИ"));
    assert(!strcmp(settings_text(8, "Language"), "語言"));  // Traditional Chinese (language 8)
    assert(!strcmp(settings_text(8, "SETTINGS"), "設定"));
    assert(!strcmp(settings_text(8, "Misc"), "雜項"));
    assert(!strcmp(settings_text(9, "SETTINGS"), "苍蓝星炼丹炉"));  // Meme Chinese (language 9)
    assert(!strcmp(settings_text(9, "Language"), "说哪国话"));
    assert(!strcmp(settings_text(10, "Language"), "ภาษา"));  // Thai (language 10, complete table)
    assert(!strcmp(settings_text(10, "SETTINGS"), "การตั้งค่า"));
    assert(!strcmp(settings_text(10, "Save"), "บันทึก"));
    // Thai: long help paragraphs are translated too (complete table).
    assert(!strcmp(settings_text(10, "Language of the settings menu (F1, or Minus + Plus on a controller)"),
                   "ภาษาของเมนูการตั้งค่า (F1 หรือ Minus + Plus บนคอนโทรลเลอร์)"));
    assert(!strcmp(settings_text(11, "SETTINGS"), "设定"));  // Classical Chinese (language 11, complete table)
    assert(!strcmp(settings_text(11, "Language"), "所用之语"));
    // Traditional/Meme Chinese missing a key fall back to Simplified Chinese, then English.
    assert(!strcmp(settings_text(8, "Not a translated key at all."), "Not a translated key at all."));
    assert(!strcmp(settings_text(1, "Gameplay"), "Jugabilidad"));  // (the formerly missing 131 Spanish strings)
    assert(!strcmp(settings_text(1, "Duplicate quest ID."), "ID de misión repetido."));
    char *text = read_file(path);
    assert(strstr(text, "; Keep this comment\r\n"));
    assert(strstr(text, "; camera comment"));
    assert(strstr(text, "FutureOption = preserve-me"));
    assert(strstr(text, "Resolution = Desktop") && strstr(text, "RenderResolution = Auto"));
    // Unchanged values keep the player's spelling; changed numbers are written short.
    assert(strstr(text, "Mode = Borderless Window\r\n") && strstr(text, "AspectRatio = 21:9\r\n"));
    assert(strstr(text, "FOV = 1.2 ; camera comment") && strstr(text, "MouseSensitivity = 2.5\r\n"));
    assert(!strstr(text, "Quest101 ="));
    assert(strstr(text, "Quest102 = 1, 2, 3, 4"));
    assert(strstr(text, "FPS = 120") && strstr(text, "FrameRate = 120"));
    assert(strstr(text, "Volume = 25") && strstr(text, "ConfirmExit = Off"));
    assert(strstr(text, "Language = Spanish") && strstr(text, "ButtonIcons = PlayStation"));
    // Invalid edits must leave both the file and the live audio setting intact.
    Config bad=c;bad.menu_confirm=3;assert(!config_save(&bad,error,sizeof error));
    bad=c;bad.menu_scale=49;assert(!config_save(&bad,error,sizeof error));
    bad.menu_scale=201;assert(!config_save(&bad,error,sizeof error));
    bad=c;bad.forge_scale=49;assert(!config_save(&bad,error,sizeof error));
    bad.forge_scale=301;assert(!config_save(&bad,error,sizeof error));
    bad = c; bad.button_icons = 3;
    assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.language = 12;  // (0-11: English, Spanish, Chinese, Korean, Japanese, French, German, Russian, Hant, Meme, Thai, Classical)
    assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.fov = NAN;
    assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.ldn_port = 0; assert(!config_save(&bad, error, sizeof error));
    bad = c; strcpy(bad.ldn_join, "host\nFPS=30"); assert(!config_save(&bad, error, sizeof error));
    bad = c; bad.hp.quests = 2; bad.hp.quest[1] = bad.hp.quest[0];
    assert(!config_save(&bad, error, sizeof error));
    char *after = read_file(path); assert(!strcmp(text, after)); free(after);
    set_env("MHGU_CONFIG", "missing-settings-parent/settings.ini");
    bad = c; bad.volume = 90; bad.language = 0; bad.fps=30; bad.fov=2; bad.msaa=1; bad.vsync=1; bad.fxaa=1; bad.face_buttons=FACE_POSITION; bad.background_input=1; bad.mouse_sensitivity=9;
    assert(!config_save(&bad, error, sizeof error));
    assert(fabsf(config_audio_gain() - 0.25f) < 0.001f);
    assert(config_live_fps()==120 && config_live_msaa()==4 && !config_live_vsync() && !config_live_fxaa());
    assert(config_live_face_buttons()==FACE_LABEL && !config_live_background_input() && config_live_mouse_sensitivity()==2.5f);
    assert(fabsf(config_live_fov()-1.2f)<0.001f);
    assert(config_language() == 1); // Failed writes must not change the UI language.
    set_env("MHGU_CONFIG", path);
    set_env("MHGU_WINDOW", ""); set_env("MHGU_FOV", ""); set_env("MHGU_FRAMERATE", "");
    set_env("MHGU_UPSCALER", "FSR3");  // the A/B override, before it is cleared below
    g_config = initial; config_load();
    assert(g_config.upscaler_method == UPSCALER_FSR3);
    set_env("MHGU_UPSCALER", "");
    g_config = initial; config_load();
    Config loaded = config_editable();
    assert(loaded.language == 1 && config_language() == 1 && loaded.button_icons == 2);
    assert(!loaded.allow_live_join);  // (AllowLiveJoin persists as Off and stays hot)
    assert(loaded.menu_scale == 170 && loaded.forge_scale == 250 && loaded.menu_confirm == MENU_CONFIRM_SOUTH);

    assert(config_live_menu_confirm() == MENU_CONFIRM_SOUTH);
    assert(loaded.fps == 120 && loaded.volume == 25 && loaded.hp.quests == 1);
    assert(loaded.hp.quest[0].quest == 102 && loaded.hp.quest[0].scale[3] == 4);
    assert(loaded.width == 0 && loaded.render_w == 0);
    assert(!loaded.confirm_exit && fabsf(loaded.fov - 1.2f) < 0.001f);
    assert(!config_restart_required(&loaded));
    assert(config_live_fps()==120 && config_live_msaa()==4 && config_live_face_buttons()==FACE_LABEL);
    assert(config_restart_key("RenderResolution") && !config_restart_key("FOV"));
    assert(!config_restart_key("MSAA") && !config_restart_key("VSync") && !config_restart_key("FaceButtons"));
    assert(config_restart_key("framerate") == config_restart_key("FPS") && !config_restart_key("NoSuchKey"));
    // The menu's help: the default ini's comments, wrapped lines joined, the default last (none when empty)
    char help[2048];
    assert(config_help("FPS", help, sizeof help) && !strcmp(help, "Framerate cap\nBetween 30 and 240\nDefault: 60"));
    assert(config_help("3Players", help, sizeof help) && !strncmp(help, "Playercount-specific HP multipliers", 35));
    assert(config_help("Server", help, sizeof help) && strstr(help, " and Search Hubs shows") && !strstr(help, "Default"));
    assert(config_help("Key", help, sizeof help) && !strncmp(help, "Matchmaking key:", 16));
    assert(config_help("AllowLiveJoin", help, sizeof help) &&
           !strcmp(help, "Allow joining an ongoing quest and admitting new hunters to this quest.\n"
                         "The F1 menu has one switch for this and LateJoin; both keys must be On (either Off disables both).\n"
                         "Default: On"));
    assert(config_help("DrawDistance", help, sizeof help) && strstr(help, "twice as far, 0.5 half") && strstr(help, "\nBetween 0"));
    assert(!config_help("NoSuchKey", help, sizeof help));
    // A second save must not append duplicate sections or change resolved Auto settings.
    assert(config_save(&loaded, error, sizeof error));
    after = read_file(path); assert(!strcmp(text, after)); free(text); free(after);
    loaded.language = 0; loaded.button_icons = 1;
    assert(config_save(&loaded, error, sizeof error) && config_language() == 0);
    g_config = initial; config_load();
    assert(config_editable().language == 0 && config_language() == 0 && config_editable().button_icons == 1);
    bool waiting=true;
    assert(menu_release_buttons(0x41,0xf,&waiting)==0x40 && waiting);
    assert(menu_release_buttons(0x42,0xf,&waiting)==0x40 && waiting);
    assert(menu_release_buttons(0x40,0xf,&waiting)==0x40 && !waiting);
    assert(menu_release_buttons(0x42,0xf,&waiting)==0x42);
    int confirm, cancel;
    menu_confirm_buttons(MENU_CONFIRM_ORIGINAL,1,0,1,0,&confirm,&cancel);assert(confirm&&!cancel);
    menu_confirm_buttons(MENU_CONFIRM_SOUTH,1,0,0,1,&confirm,&cancel);assert(confirm&&!cancel);
    menu_confirm_buttons(MENU_CONFIRM_SOUTH,1,0,1,0,&confirm,&cancel);assert(!confirm&&cancel);
    menu_confirm_buttons(MENU_CONFIRM_EAST,0,1,0,1,&confirm,&cancel);assert(confirm&&!cancel);
    assert(menu_confirm_position(MENU_CONFIRM_SOUTH,1,0,0)==0);
    assert(menu_confirm_position(MENU_CONFIRM_SOUTH,1,0,1)==1);
    Config fsr_config=config_editable();
    assert(config_defaults().sync_small_monsters==1);
    assert(config_defaults().room_type==0);
    assert(config_defaults().allow_live_join==1);
    assert(config_defaults().late_join==1);
    assert(config_defaults().accept_modded_damage==0);
    assert(config_defaults().share_urgent==1);
    assert(config_defaults().share_deviant==1);
    assert(config_defaults().shader_prewarm==1);
    assert(config_defaults().loading_indicator==1);
    assert(config_defaults().draw_distance==1.0f);
    {  // [Performance] VSync: Off / On (Low latency) / Smooth, old On/Off spellings still read; live
        assert(config_defaults().vsync==VSYNC_LOW_LATENCY);
        const ConfigSetting *vs=config_setting("VSync");
        Config t=config_defaults(); char v[32];
        assert(vs && !vs->restart);
        assert(config_parse(vs,"Smooth",&t) && t.vsync==VSYNC_SMOOTH); config_format(vs,&t,v,sizeof v); assert(!strcmp(v,"Smooth"));
        assert(config_parse(vs,"low latency",&t) && t.vsync==VSYNC_LOW_LATENCY); config_format(vs,&t,v,sizeof v); assert(!strcmp(v,"On"));
        assert(config_parse(vs,"off",&t) && t.vsync==VSYNC_OFF && config_parse(vs,"1",&t) && t.vsync==VSYNC_LOW_LATENCY);
        assert(config_parse(vs,"true",&t) && t.vsync==VSYNC_LOW_LATENCY && !config_parse(vs,"maybe",&t));
        Config live=config_editable(); live.vsync=VSYNC_SMOOTH;
        assert(config_save(&live,error,sizeof error) && config_live_vsync()==VSYNC_SMOOTH && !config_restart_required(&live));
        live.vsync=VSYNC_LOW_LATENCY; assert(config_save(&live,error,sizeof error) && config_live_vsync()==VSYNC_LOW_LATENCY);
    }
    {  // [Graphics] AnisotropicFiltering: Off..16x, other spellings, nothing in between; live, no restart
        assert(config_defaults().aniso==1);
        const ConfigSetting *af=config_setting("AnisotropicFiltering");
        Config t=config_defaults(); char v[32];
        assert(af && config_setting("AF")==af && !af->restart);
        assert(config_parse(af,"8x",&t) && t.aniso==8 && config_parse(af,"16",&t) && t.aniso==16);
        config_format(af,&t,v,sizeof v); assert(!strcmp(v,"16x"));
        assert(config_parse(af,"Off",&t) && t.aniso==1); config_format(af,&t,v,sizeof v); assert(!strcmp(v,"Off"));
        assert(!config_parse(af,"3x",&t) && !config_parse(af,"32x",&t));
        Config live=config_editable(); live.aniso=4; assert(config_save(&live,error,sizeof error) && config_live_aniso()==4);
        assert(!config_restart_required(&live));
        live.aniso=1; assert(config_save(&live,error,sizeof error) && config_live_aniso()==1);
    }
    assert(config_defaults().mute_in_background==0);
    assert(config_defaults().combo_window==COMBO_LENIENT);
    assert(config_defaults().fxaa_mode==FXAA_ORIGINAL);
    fsr_config.fsr=1;fsr_config.fsr_quality=FSR_BALANCED;fsr_config.upscaler_method=UPSCALER_SGSR2;
    fsr_config.fsr_sharpness=.65f;fsr_config.fsr_objmotion=0;fsr_config.fsr_reactive=.35f;fsr_config.fsr_animsurf=0;
    fsr_config.msaa=8;fsr_config.fxaa=1;
    assert(config_save(&fsr_config,error,sizeof error));assert(config_restart_required(&fsr_config));
    text = read_file(path);
    assert(strstr(text, "Sharpness = 0.65\r\n") && strstr(text, "Reactive = 0.35\r\n") && strstr(text, "Upscaler = FSR4\r\n") &&
           strstr(text, "Method = SGSR2\r\n"));
    free(text);
    g_config=initial;config_load();Config fsr_saved=config_editable();
    assert(fsr_saved.fsr && fsr_saved.fsr_quality==FSR_BALANCED && fsr_saved.upscaler_method==UPSCALER_SGSR2);
    assert(config_restart_key("Method"));
    assert(fabsf(fsr_saved.fsr_sharpness-.65f)<.001f && fabsf(fsr_saved.fsr_reactive-.35f)<.001f);
    assert(!fsr_saved.fsr_objmotion && !fsr_saved.fsr_animsurf);
    assert(config_live_msaa()==1 && config_live_fxaa()==0);
    fsr_saved.volume=37;assert(config_save(&fsr_saved,error,sizeof error));
    assert(config_editable().msaa==8 && config_editable().fxaa==1);
    assert(config_live_msaa()==1 && config_live_fxaa()==0); // Saving cannot undo FSR's AA override.
    assert(fabsf(config_live_fsr_sharpness()-.65f)<.001f && fabsf(config_live_fsr_reactive()-.35f)<.001f);
    fsr_saved.fsr_sharpness=.2f;fsr_saved.fsr_reactive=.5f;  // Sharpness and Reactive: live at the Save, no restart
    assert(config_save(&fsr_saved,error,sizeof error) && !config_restart_required(&fsr_saved));
    assert(fabsf(config_live_fsr_sharpness()-.2f)<.001f && fabsf(config_live_fsr_reactive()-.5f)<.001f);
    assert(!config_restart_key("Sharpness") && !config_restart_key("Reactive"));
    bad=fsr_saved;bad.upscaler_method=7;assert(!config_save(&bad,error,sizeof error));
    bad=fsr_saved;bad.fsr_quality=5;assert(!config_save(&bad,error,sizeof error));
    bad=fsr_saved;bad.fsr_sharpness=NAN;assert(!config_save(&bad,error,sizeof error));
    bad=fsr_saved;bad.fsr_reactive=1.1f;assert(!config_save(&bad,error,sizeof error));
    bad=fsr_saved;bad.fsr_objmotion=2;assert(!config_save(&bad,error,sizeof error));
    fsr_saved.hp.quests=HP_QUESTS_MAX;
    for(int i=0;i<HP_QUESTS_MAX;i++){fsr_saved.hp.quest[i].quest=50000+i;for(int j=0;j<4;j++)fsr_saved.hp.quest[i].scale[j]=1;}
    for(int quality=FSR_NATIVE;quality<=FSR_ULTRA_PERFORMANCE;quality++){
        fsr_saved.fsr_quality=quality;assert(config_save(&fsr_saved,error,sizeof error));
        g_config=initial;config_load();assert(config_editable().fsr_quality==quality);
        assert(config_editable().hp.quests==HP_QUESTS_MAX && config_editable().hp.quest[255].quest==50255);
    }
    fsr_saved.fsr=0;assert(config_save(&fsr_saved,error,sizeof error));
    assert(config_live_msaa()==1 && config_live_fxaa()==0); // Remains active until restart.
    g_config=initial;config_load();assert(config_live_msaa()==8 && config_live_fxaa()==1);
    // [Keybinds]: SDL's key names, the mouse's, Comma for ','; up to two or None; the recomp's own keys refused
    Config keys = config_editable();
    assert(keys.binds[BIND_X][0] == KEY_MOUSE + SDL_BUTTON_LEFT && keys.binds[BIND_PLUS][1] == SDL_SCANCODE_KP_ENTER);
    assert(config_live_bind(BIND_MOVE_UP, 0) == SDL_SCANCODE_W && config_live_bind(BIND_A, 0) == KEY_MOUSE + SDL_BUTTON_RIGHT);
    const ConfigSetting *bind_b = config_bind_setting(BIND_B);
    assert(bind_b && !strcmp(bind_b->key, "B") && config_setting("leftstickclick") == config_bind_setting(BIND_LSTICK));
    char value[256];
    assert(config_parse(bind_b, " comma ,Mouse 5", &keys) && keys.binds[BIND_B][0] == SDL_SCANCODE_COMMA &&
           keys.binds[BIND_B][1] == KEY_MOUSE + SDL_BUTTON_X2);
    config_format(bind_b, &keys, value, sizeof value); assert(!strcmp(value, "Comma, Mouse 5"));
    {  // the wheel: a key of its own, on the item bar by default
        Config wheel = keys;
        assert(config_editable().binds[BIND_ITEM_LEFT][0] == KEY_WHEEL_UP && !config_editable().binds[BIND_ITEM_LEFT][1]);
        assert(config_editable().binds[BIND_ITEM_RIGHT][0] == KEY_WHEEL_DOWN);
        assert(config_editable().binds[BIND_Y][1] == KEY_MOUSE + SDL_BUTTON_MIDDLE);
        assert(config_setting("itemleft") == config_bind_setting(BIND_ITEM_LEFT));
        assert(config_parse(bind_b, "wheel down, Mouse 4", &wheel) && wheel.binds[BIND_B][0] == KEY_WHEEL_DOWN &&
               wheel.binds[BIND_B][1] == KEY_MOUSE + SDL_BUTTON_X1);
        config_format(bind_b, &wheel, value, sizeof value); assert(!strcmp(value, "Wheel Down, Mouse 4"));
    }
    Config parsed = keys;
    assert(!config_parse(bind_b, "F12", &keys) && !config_parse(bind_b, "Escape", &keys) && !config_parse(bind_b, ",", &keys));
    assert(!config_parse(bind_b, "A, B, C", &keys) && !config_parse(bind_b, "NoSuchKey", &keys));
    assert(!memcmp(keys.binds, parsed.binds, sizeof keys.binds));  // (a value it doesn't take leaves the keys alone)
    assert(config_parse(bind_b, "None", &keys) && !keys.binds[BIND_B][0] && !keys.binds[BIND_B][1]);
    config_format(bind_b, &keys, value, sizeof value); assert(!strcmp(value, "None"));
    keys.binds[BIND_B][0] = SDL_SCANCODE_F;
    assert(config_save(&keys, error, sizeof error) && config_live_bind(BIND_B, 0) == SDL_SCANCODE_F);
    // A mod's keys for a row (forge_input_setKeybind): over the settings' while set, the settings' kept; NULL: theirs again
    int mod_keys[BIND_KEYS] = {0};
    assert(!config_parse_keys("F12", mod_keys) && !config_parse_keys("A, B, C", mod_keys));
    assert(config_parse_keys("Left Ctrl, Q", mod_keys) && mod_keys[0] == SDL_SCANCODE_LCTRL && mod_keys[1] == SDL_SCANCODE_Q);
    config_format_keys(mod_keys, value, sizeof value); assert(!strcmp(value, "Left Ctrl, Q"));
    assert(!config_mod_bound(BIND_B));
    config_mod_bind(BIND_B, mod_keys);
    assert(config_mod_bound(BIND_B) && config_live_bind(BIND_B, 1) == SDL_SCANCODE_Q && config_player_bind(BIND_B, 0) == SDL_SCANCODE_F);
    config_mod_bind(BIND_B, NULL);
    assert(!config_mod_bound(BIND_B) && config_live_bind(BIND_B, 0) == SDL_SCANCODE_F);
    text = read_file(path);
    // (the section added to the file has the platform's line ends)
    assert((strstr(text, "\nB = F\r\n") || strstr(text, "\nB = F\n")) && strstr(text, "\nPlus = Return, Keypad Enter"));
    free(text);
    bad = keys; bad.binds[BIND_A][1] = SDL_SCANCODE_F1; assert(!config_save(&bad, error, sizeof error));
    bad = keys; bad.binds[BIND_A][1] = KEY_MOUSE + 9; assert(!config_save(&bad, error, sizeof error));
    g_config = initial; config_load();
    assert(config_editable().binds[BIND_B][0] == SDL_SCANCODE_F && !config_editable().binds[BIND_B][1]);
    assert(config_editable().binds[BIND_RSTICK][1] == SDL_SCANCODE_RALT);
    remove(path);
    // A new player (no file yet): the menu in the system's language, when the menu has it, written to the new file;
    // a file that is there keeps its own (English above, with no Language line)
    const char *const locales[][2] = {
        {"ko-KR", "\nLanguage = 한국어"}, {"zh_TW", "\nLanguage = 繁體中文"}, {"es", "\nLanguage = Spanish"},
        {"ja-JP", "\nLanguage = 日本語"}, {"fr-FR", "\nLanguage = Français"}, {"de-DE", "\nLanguage = Deutsch"},
        {"ru-RU", "\nLanguage = Русский"}, {"zh_CN", "\nLanguage = 中文"}, {"th_TH", "\nLanguage = ไทย"},
        {"zh-HK", "\nLanguage = 繁體中文"}, {"pt-BR", "\nLanguage = English"}, {"en-US", "\nLanguage = English"}};
    const int want_lang[] = {3, 8, 1, 4, 5, 6, 7, 2, 10, 8, 0, 0};
    for (int i = 0; i < (int)(sizeof locales / sizeof locales[0]); i++) {
        set_env("MHGU_LOCALE", locales[i][0]);
        g_config = initial; config_load();
        text = read_file(path);
        const char *at = strstr(text, locales[i][1]);  // (the platform's line ends)
        assert(g_config.language == want_lang[i] && at && strchr("\r\n", at[strlen(locales[i][1])]));
        free(text);
        g_config = initial; config_load();  // (the file now there: what it says)
        assert(g_config.language == want_lang[i]);
        remove(path);
    }
    // The newer languages save and reload through [Application] Language (the canonical names; aliases like
    // "zh-TW", "hant", "meme", "thai" parse to the same indices).
    const struct { int index; const char *line; } saved[] = {
        {4, "\nLanguage = 日本語"}, {5, "\nLanguage = Français"}, {6, "\nLanguage = Deutsch"},
        {7, "\nLanguage = Русский"}, {8, "\nLanguage = 繁體中文"}, {9, "\nLanguage = 梗体中文"},
        {10, "\nLanguage = ไทย"}};
    for (int i = 0; i < (int)(sizeof saved / sizeof saved[0]); i++) {
        Config lc = initial;
        lc.language = saved[i].index;
        assert(config_save(&lc, error, sizeof error));
        text = read_file(path);
        assert(text && strstr(text, saved[i].line));
        free(text);
        g_config = initial; config_load();
        assert(config_editable().language == saved[i].index && config_language() == saved[i].index);
        remove(path);
    }
    const struct { const char *alias; int index; } aliases[] = {
        {"Language = zh-TW", 8}, {"Language = hant", 8}, {"Language = traditionalchinese", 8},
        {"Language = meme", 9}, {"Language = zh_meme", 9}, {"Language = thai", 10}, {"Language = th", 10},
        {"Language = wenyan", 11}, {"Language = lzh", 11}};
    for (int i = 0; i < (int)(sizeof aliases / sizeof aliases[0]); i++) {
        FILE *f = fopen(path, "w");
        assert(f && fprintf(f, "[Application]\n%s\n", aliases[i].alias) > 0 && fclose(f) == 0);
        g_config = initial; config_load();
        assert(config_editable().language == aliases[i].index && config_language() == aliases[i].index);
        remove(path);
    }
#ifdef _WIN32
    set_env("MHGU_LOCALE", NULL);
#else
    unsetenv("MHGU_LOCALE");
#endif
    {  // [Touch] Floating stick and combos: default template, save/load, live masks, trimmed names
        assert(!config_defaults().touch_floating_left);
        assert(config_defaults().touch_hide_with_controller == 0);  // (Android default On; PC/OHOS Off)
        {
            const ConfigSetting *hs = config_setting("HideWithController");
            assert(hs && hs->section && !strcmp(hs->section, "Touch") && hs->kind == SET_BOOL && !hs->restart);
            assert(config_help("HideWithController", help, sizeof help) && strstr(help, "controller") && strstr(help, "disconnects"));
        }
        assert(config_defaults().touch_combo[0][0] == 0 && config_defaults().touch_combo[TOUCH_COMBOS - 1][0] == 0);
        assert(config_defaults().touch_combo_name[0][0] == 0 &&
               config_defaults().touch_combo_name[TOUCH_COMBOS - 1][0] == 0);
        assert(config_defaults().touch_combo_pad[0][0] == 0 && config_defaults().touch_combo_pad[TOUCH_COMBOS - 1][0] == 0);
        assert(config_defaults().touch_combo_key[0][0] == 0 && config_defaults().touch_combo_key[TOUCH_COMBOS - 1][0] == 0);
        assert(config_help("Combo1", help, sizeof help) && strstr(help, "A+X") && strstr(help, "Empty"));
        assert(config_help("Combo6", help, sizeof help) && strstr(help, "A+X") && strstr(help, "Empty"));
        assert(config_help("Combo1Name", help, sizeof help) && strstr(help, "label") && strstr(help, "A+X"));
        assert(config_help("Combo6Name", help, sizeof help) && strstr(help, "One line"));
        assert(config_help("Combo1Pad", help, sizeof help) && strstr(help, "pad:") && strstr(help, "back paddle"));
        assert(config_help("Combo6Key", help, sizeof help) && strstr(help, "key:") && strstr(help, "key:c"));
        for (int k = 0; k < TOUCH_COMBOS; k++) {  // every row in the settings table, under its ini key, live
            char key[32];
            snprintf(key, sizeof key, "Combo%d", k + 1);
            const ConfigSetting *s = config_setting(key);
            assert(s && s->kind == SET_TEXT && !s->restart && s->field2 == TOUCH_COMBO_TEXT);
            snprintf(key, sizeof key, "Combo%dName", k + 1);
            s = config_setting(key);
            assert(s && s->kind == SET_TEXT && !s->restart && s->field2 == TOUCH_COMBO_NAME);
            snprintf(key, sizeof key, "Combo%dPad", k + 1);
            s = config_setting(key);
            assert(s && s->kind == SET_TEXT && !s->restart && s->field2 == TOUCH_COMBO_TRIGGER);
            snprintf(key, sizeof key, "Combo%dKey", k + 1);
            s = config_setting(key);
            assert(s && s->kind == SET_TEXT && !s->restart && s->field2 == TOUCH_COMBO_TRIGGER);
        }
        char combo_path[1200];
        snprintf(combo_path, sizeof combo_path, "%s.combos", path);
        remove(combo_path);
        set_env("MHGU_CONFIG", combo_path);
        g_config = initial; config_load();  // (missing: writes the default template)
        text = read_file(combo_path);
        assert(strstr(text, "FloatingLeftStick = Off") && !config_live_touch_floating_left());
        assert(strstr(text, "HideWithController = Off") && !config_live_touch_hide_with_controller());
        assert(strstr(text, "Combined buttons: six extra on-screen buttons"));
        assert(strstr(text, "Combo1 =\n") || strstr(text, "Combo1 =\r\n"));
        assert(strstr(text, "Combo6 =\n") || strstr(text, "Combo6 =\r\n"));
        assert(strstr(text, "Combo1Name =\n") || strstr(text, "Combo1Name =\r\n"));
        assert(strstr(text, "Combo6Name =\n") || strstr(text, "Combo6Name =\r\n"));
        assert(strstr(text, "Combo1Pad =\n") || strstr(text, "Combo1Pad =\r\n"));
        assert(strstr(text, "Combo6Pad =\n") || strstr(text, "Combo6Pad =\r\n"));
        assert(strstr(text, "Combo1Key =\n") || strstr(text, "Combo1Key =\r\n"));
        assert(strstr(text, "Combo6Key =\n") || strstr(text, "Combo6Key =\r\n"));
        assert(strstr(text, "Combo1Pad") && strstr(text, "pad:lpaddle1"));
        free(text);
        Config combos = config_editable();
        combos.touch_floating_left = 1;
        combos.touch_hide_with_controller = 1;
        assert(!combos.touch_combo[0][0] && !combos.touch_combo_name[0][0]);
        snprintf(combos.touch_combo[0], sizeof combos.touch_combo[0], "A+X");
        snprintf(combos.touch_combo_name[0], sizeof combos.touch_combo_name[0], "  Heal  ");
        snprintf(combos.touch_combo[1], sizeof combos.touch_combo[1], "zl + r");
        snprintf(combos.touch_combo[2], sizeof combos.touch_combo[2], "L+Up");
        snprintf(combos.touch_combo_name[2], sizeof combos.touch_combo_name[2], "Jump");
        snprintf(combos.touch_combo[3], sizeof combos.touch_combo[3], "Bad+Button");  // (saved; the parser: no mask)
        snprintf(combos.touch_combo_name[3], sizeof combos.touch_combo_name[3], "  Bad  ");
        snprintf(combos.touch_combo[4], sizeof combos.touch_combo[4], "A+A");  // (duplicates: one bit)
        snprintf(combos.touch_combo_name[5], sizeof combos.touch_combo_name[5], "   ");  // (blank: "")
        snprintf(combos.touch_combo_pad[0], sizeof combos.touch_combo_pad[0], "  pad:lpaddle1  ");
        snprintf(combos.touch_combo_key[0], sizeof combos.touch_combo_key[0], "key:c");
        snprintf(combos.touch_combo_pad[2], sizeof combos.touch_combo_pad[2], "pad:south");
        snprintf(combos.touch_combo_key[2], sizeof combos.touch_combo_key[2], "  key:space  ");
        assert(config_save(&combos, error, sizeof error));
        text = read_file(combo_path);
        assert(strstr(text, "FloatingLeftStick = On") && config_live_touch_floating_left());
        assert(strstr(text, "HideWithController = On") && config_live_touch_hide_with_controller());
        assert(strstr(text, "Combo1 = A+X") && strstr(text, "Combo2 = zl + r") && strstr(text, "Combo3 = L+Up"));
        assert(strstr(text, "Combo1Name =   Heal  ") && strstr(text, "Combo3Name = Jump"));
        assert(strstr(text, "Combo1Pad =   pad:lpaddle1  ") && strstr(text, "Combo1Key = key:c"));
        assert(strstr(text, "Combo3Pad = pad:south") && strstr(text, "Combo3Key =   key:space  "));
        free(text);
        uint32_t mask;
        char trig_pad[TOUCH_COMBO_TRIGGER], trig_key[TOUCH_COMBO_TRIGGER];
        config_live_touch_combo_triggers(0, trig_pad, sizeof trig_pad, trig_key, sizeof trig_key);
        assert(!strcmp(trig_pad, "pad:lpaddle1") && !strcmp(trig_key, "key:c"));
        config_live_touch_combo_triggers(2, trig_pad, sizeof trig_pad, trig_key, sizeof trig_key);
        assert(!strcmp(trig_pad, "pad:south") && !strcmp(trig_key, "key:space"));
        config_live_touch_combo_triggers(5, trig_pad, sizeof trig_pad, trig_key, sizeof trig_key);
        assert(!trig_pad[0] && !trig_key[0]);
        config_live_touch_combo_triggers(-1, trig_pad, sizeof trig_pad, trig_key, sizeof trig_key);
        assert(!trig_pad[0] && !trig_key[0]);
        config_live_touch_combo_triggers(TOUCH_COMBOS, trig_pad, sizeof trig_pad, trig_key, sizeof trig_key);
        assert(!trig_pad[0] && !trig_key[0]);
        config_live_touch_combo_triggers(0, NULL, 0, NULL, 0);
        char name[TOUCH_COMBO_NAME];
        config_live_touch_combo(0, &mask, name, sizeof name);
        assert(mask == ((1u << BTN_A) | (1u << BTN_X)) && !strcmp(name, "Heal"));
        config_live_touch_combo(1, &mask, name, sizeof name);
        assert(mask == ((1u << BTN_ZL) | (1u << BTN_R)) && !name[0]);
        config_live_touch_combo(2, &mask, name, sizeof name);
        assert(mask == ((1u << BTN_L) | (1u << BTN_UP)) && !strcmp(name, "Jump"));
        config_live_touch_combo(3, &mask, name, sizeof name);
        assert(mask == 0 && !strcmp(name, "Bad"));
        config_live_touch_combo(4, &mask, name, sizeof name);
        assert(mask == (1u << BTN_A) && !name[0]);
        config_live_touch_combo(5, &mask, name, sizeof name);
        assert(mask == 0 && !name[0]);
        config_live_touch_combo(-1, &mask, name, sizeof name);
        assert(mask == 0 && !name[0]);
        config_live_touch_combo(TOUCH_COMBOS, &mask, name, sizeof name);
        assert(mask == 0 && !name[0]);
        name[0] = '!';
        config_live_touch_combo(0, NULL, name, sizeof name);
        assert(!strcmp(name, "Heal"));
        config_live_touch_combo(0, &mask, NULL, 0);
        assert(mask == ((1u << BTN_A) | (1u << BTN_X)));
        g_config = initial; config_load();  // reload from the file: names trimmed, invalid text kept, mask 0
        Config reloaded = config_editable();
        assert(reloaded.touch_floating_left && config_live_touch_floating_left());
        assert(!strcmp(reloaded.touch_combo[0], "A+X") && !strcmp(reloaded.touch_combo_name[0], "Heal"));
        assert(!strcmp(reloaded.touch_combo[1], "zl + r") && !reloaded.touch_combo_name[1][0]);
        assert(!strcmp(reloaded.touch_combo[2], "L+Up") && !strcmp(reloaded.touch_combo_name[2], "Jump"));
        assert(!strcmp(reloaded.touch_combo[3], "Bad+Button") && !strcmp(reloaded.touch_combo_name[3], "Bad"));
        assert(!strcmp(reloaded.touch_combo[4], "A+A") && !reloaded.touch_combo_name[4][0]);
        assert(!reloaded.touch_combo[5][0] && !reloaded.touch_combo_name[5][0]);
        assert(!strcmp(reloaded.touch_combo_pad[0], "pad:lpaddle1") && !strcmp(reloaded.touch_combo_key[0], "key:c"));
        assert(!strcmp(reloaded.touch_combo_pad[2], "pad:south") && !strcmp(reloaded.touch_combo_key[2], "key:space"));
        assert(!reloaded.touch_combo_pad[1][0] && !reloaded.touch_combo_key[1][0]);
        config_live_touch_combo_triggers(0, trig_pad, sizeof trig_pad, trig_key, sizeof trig_key);
        assert(!strcmp(trig_pad, "pad:lpaddle1") && !strcmp(trig_key, "key:c"));
        config_live_touch_combo(0, &mask, name, sizeof name);
        assert(mask == ((1u << BTN_A) | (1u << BTN_X)) && !strcmp(name, "Heal"));
        config_live_touch_combo(3, &mask, name, sizeof name);
        assert(mask == 0 && !strcmp(name, "Bad"));
        // A changed name only updates the live name (the mask stays); clearing a combination updates both.
        snprintf(reloaded.touch_combo_name[1], sizeof reloaded.touch_combo_name[1], "  ZL R  ");
        assert(config_save(&reloaded, error, sizeof error));
        config_live_touch_combo(1, &mask, name, sizeof name);
        assert(mask == ((1u << BTN_ZL) | (1u << BTN_R)) && !strcmp(name, "ZL R"));
        reloaded.touch_combo[0][0] = 0;
        reloaded.touch_combo_name[0][0] = 0;
        assert(config_save(&reloaded, error, sizeof error));
        config_live_touch_combo(0, &mask, name, sizeof name);
        assert(mask == 0 && !name[0]);
        remove(combo_path);
        set_env("MHGU_CONFIG", path);
        g_config = initial; config_load();
    }
    {   // [Display] StreamerMode: off by default; a hot choice, per-device layout/opacity, theme/custom colours, mouse trail, privacy
        const ConfigSetting *s;
        assert(config_defaults().streamer_mode == STREAMER_OFF && config_live_streamer_mode() == STREAMER_OFF);
        assert(config_defaults().streamer_pad_position == STREAMER_POS_BL && config_defaults().streamer_pad_size == STREAMER_SIZE_MEDIUM);
        assert(config_defaults().streamer_key_position == STREAMER_POS_BL && config_defaults().streamer_key_size == STREAMER_SIZE_MEDIUM);
        assert(config_defaults().streamer_pad_opacity == 100 && config_defaults().streamer_key_opacity == 100);
        assert(!config_defaults().streamer_compact_keyboard && config_defaults().streamer_history);
        assert(config_defaults().streamer_theme == STREAMER_THEME_DARK && config_defaults().streamer_mouse_trail &&
               config_defaults().streamer_privacy);
        assert(!strcmp(config_defaults().streamer_custom_bg, "070B11") && !strcmp(config_defaults().streamer_custom_accent, "6FD8FF") &&
               !strcmp(config_defaults().streamer_custom_live, "78F0AA"));
        s = config_setting("StreamerMode");
        assert(s && s->section && !strcmp(s->section, "Display") && s->kind == SET_CHOICE && !s->restart &&
               s->choices && !strcmp(s->choices, "Off,Auto,Controller,Keyboard"));
        s = config_setting("StreamerControllerPosition");
        assert(s && s->kind == SET_CHOICE && !s->restart && !strcmp(s->choices, "BottomLeft,BottomRight,TopLeft,TopRight"));
        s = config_setting("StreamerControllerSize");
        assert(s && s->kind == SET_CHOICE && !s->restart && !strcmp(s->choices, "Small,Medium,Large"));
        s = config_setting("StreamerKeyboardPosition");
        assert(s && s->kind == SET_CHOICE && !s->restart && !strcmp(s->choices, "BottomLeft,BottomRight,TopLeft,TopRight"));
        s = config_setting("StreamerKeyboardSize");
        assert(s && s->kind == SET_CHOICE && !s->restart && !strcmp(s->choices, "Small,Medium,Large"));
        s = config_setting("StreamerControllerOpacity");
        assert(s && s->kind == SET_INT && !s->restart && s->min == 30 && s->max == 100);
        s = config_setting("StreamerKeyboardOpacity");
        assert(s && s->kind == SET_INT && !s->restart && s->min == 30 && s->max == 100);
        s = config_setting("StreamerCompactKeyboard");
        assert(s && s->kind == SET_BOOL && !s->restart);
        s = config_setting("StreamerHistory");
        assert(s && s->kind == SET_BOOL && !s->restart);
        s = config_setting("StreamerTheme");
        assert(s && s->kind == SET_CHOICE && !s->restart && !strcmp(s->choices, "Dark,Blue,Gold,Hunter,Bright,Custom"));
        s = config_setting("StreamerCustomBackground");
        assert(s && s->kind == SET_TEXT && !s->restart);
        s = config_setting("StreamerCustomAccent");
        assert(s && s->kind == SET_TEXT && !s->restart);
        s = config_setting("StreamerCustomLive");
        assert(s && s->kind == SET_TEXT && !s->restart);
        s = config_setting("StreamerMouseTrail");
        assert(s && s->kind == SET_BOOL && !s->restart);
        s = config_setting("StreamerPrivacy");
        assert(s && s->kind == SET_BOOL && !s->restart);
        char h[2048];
        assert(config_help("StreamerMode", h, sizeof h) && strstr(h, "input display") && strstr(h, "Auto"));
        assert(config_help("StreamerControllerPosition", h, sizeof h) && strstr(h, "BottomLeft") && strstr(h, "Sizes"));
        assert(config_help("StreamerControllerSize", h, sizeof h) && strstr(h, "Small, Medium, Large"));
        assert(config_help("StreamerKeyboardPosition", h, sizeof h) && strstr(h, "BottomLeft"));
        assert(config_help("StreamerKeyboardSize", h, sizeof h) && strstr(h, "Small, Medium, Large"));
        assert(config_help("StreamerControllerOpacity", h, sizeof h) && strstr(h, "30 to 100"));
        assert(config_help("StreamerKeyboardOpacity", h, sizeof h) && strstr(h, "30 to 100"));
        assert(config_help("StreamerCompactKeyboard", h, sizeof h) && strstr(h, "numpad"));
        assert(config_help("StreamerHistory", h, sizeof h) && strstr(h, "APM") && strstr(h, "COMBO"));
        assert(config_help("StreamerTheme", h, sizeof h) && strstr(h, "Custom"));
        assert(config_help("StreamerCustomBackground", h, sizeof h) && strstr(h, "RRGGBB") && strstr(h, "background"));
        assert(config_help("StreamerCustomAccent", h, sizeof h) && strstr(h, "RRGGBB") && strstr(h, "accent"));
        assert(config_help("StreamerCustomLive", h, sizeof h) && strstr(h, "RRGGBB") && strstr(h, "held-input"));
        assert(config_help("StreamerMouseTrail", h, sizeof h) && strstr(h, "trail"));
        assert(config_help("StreamerPrivacy", h, sizeof h) && strstr(h, "friend codes") && strstr(h, "cloud"));
        uint32_t rgb = 0;
        assert(config_parse_color("#6FD8FF", &rgb) && rgb == 0x6FD8FFu);
        assert(config_parse_color("6fd8ff", &rgb) && rgb == 0x6FD8FFu);
        assert(config_parse_color("#070B11", &rgb) && rgb == 0x070B11u);
        assert(!config_parse_color("6FD8F", &rgb) && !config_parse_color("#6FD8FF0", &rgb) && !config_parse_color("#GGGGGG", &rgb));
        assert(!config_parse_color("", &rgb) && !config_parse_color(NULL, &rgb) && !config_parse_color("#6FD8FF", NULL));
        char masked[64];
        config_privacy_mask_code("ABCD-EFGH-JKMN-PQRS", masked, sizeof masked);
        assert(!strcmp(masked, "****-****-****-****"));
        config_privacy_mask_code("ab 12-x", masked, sizeof masked);
        assert(!strcmp(masked, "** **-*"));
        config_privacy_mask_code(NULL, masked, sizeof masked);
        assert(!masked[0]);
        config_privacy_mask_path("/home/user/save", masked, sizeof masked);
        assert(!strcmp(masked, "****"));
        config_privacy_mask_path("", masked, sizeof masked);
        assert(!masked[0]);
        config_privacy_mask_path(NULL, masked, sizeof masked);
        assert(!masked[0]);
        char streamer_path[1200];
        snprintf(streamer_path, sizeof streamer_path, "%s.streamer", path);
        remove(streamer_path);
        set_env("MHGU_CONFIG", streamer_path);
        g_config = initial; config_load();
        char *st = read_file(streamer_path);
        assert(st && strstr(st, "StreamerMode = Off") && strstr(st, "Streamer mode"));
        assert(strstr(st, "StreamerControllerPosition = BottomLeft") && strstr(st, "StreamerControllerSize = Medium"));
        assert(strstr(st, "StreamerKeyboardPosition = BottomLeft") && strstr(st, "StreamerKeyboardSize = Medium"));
        assert(strstr(st, "StreamerControllerOpacity = 100") && strstr(st, "StreamerKeyboardOpacity = 100"));
        assert(strstr(st, "StreamerCompactKeyboard = Off") && strstr(st, "StreamerHistory = On"));
        assert(strstr(st, "StreamerTheme = Dark") && strstr(st, "StreamerMouseTrail = On") && strstr(st, "StreamerPrivacy = On"));
        assert(strstr(st, "StreamerCustomBackground = 070B11") && strstr(st, "StreamerCustomAccent = 6FD8FF") &&
               strstr(st, "StreamerCustomLive = 78F0AA"));
        assert(!strstr(st, "\nStreamerOpacity ="));
        free(st);
        Config sc = config_editable();
        sc.streamer_mode = STREAMER_AUTO;
        sc.streamer_pad_position = STREAMER_POS_TR;
        sc.streamer_pad_size = STREAMER_SIZE_LARGE;
        sc.streamer_key_position = STREAMER_POS_TL;
        sc.streamer_key_size = STREAMER_SIZE_SMALL;
        sc.streamer_pad_opacity = 60;
        sc.streamer_key_opacity = 80;
        sc.streamer_compact_keyboard = 1;
        sc.streamer_history = 0;
        sc.streamer_theme = STREAMER_THEME_CUSTOM;
        sc.streamer_mouse_trail = 0;
        sc.streamer_privacy = 0;
        SDL_strlcpy(sc.streamer_custom_bg, "101820", sizeof sc.streamer_custom_bg);
        SDL_strlcpy(sc.streamer_custom_accent, "FF8C42", sizeof sc.streamer_custom_accent);
        SDL_strlcpy(sc.streamer_custom_live, "5CE1E6", sizeof sc.streamer_custom_live);
        assert(config_save(&sc, error, sizeof error) && config_live_streamer_mode() == STREAMER_AUTO &&
               config_live_streamer_pad_position() == STREAMER_POS_TR && config_live_streamer_pad_size() == STREAMER_SIZE_LARGE &&
               config_live_streamer_key_position() == STREAMER_POS_TL && config_live_streamer_key_size() == STREAMER_SIZE_SMALL &&
               config_live_streamer_pad_opacity() == 60 && config_live_streamer_key_opacity() == 80 &&
               config_live_streamer_compact_keyboard() && !config_live_streamer_history() &&
               config_live_streamer_theme() == STREAMER_THEME_CUSTOM && !config_live_streamer_mouse_trail() &&
               config_live_streamer_custom_bg() == 0x101820u && config_live_streamer_custom_accent() == 0xFF8C42u &&
               config_live_streamer_custom_live() == 0x5CE1E6u && !config_live_streamer_privacy() &&
               !config_restart_key("StreamerMode"));
        sc.streamer_mode = STREAMER_CONTROLLER;
        sc.streamer_pad_position = STREAMER_POS_BR;
        sc.streamer_pad_size = STREAMER_SIZE_SMALL;
        sc.streamer_key_position = STREAMER_POS_BR;
        sc.streamer_key_size = STREAMER_SIZE_LARGE;
        sc.streamer_pad_opacity = 100;
        sc.streamer_key_opacity = 100;
        sc.streamer_compact_keyboard = 0;
        sc.streamer_history = 1;
        sc.streamer_theme = STREAMER_THEME_LIGHT;
        sc.streamer_mouse_trail = 1;
        sc.streamer_privacy = 1;
        SDL_strlcpy(sc.streamer_custom_bg, "not-a-colour", sizeof sc.streamer_custom_bg);
        assert(config_save(&sc, error, sizeof error) && config_live_streamer_mode() == STREAMER_CONTROLLER);
        assert(config_live_streamer_pad_position() == STREAMER_POS_BR && config_live_streamer_pad_size() == STREAMER_SIZE_SMALL &&
               config_live_streamer_key_position() == STREAMER_POS_BR && config_live_streamer_key_size() == STREAMER_SIZE_LARGE &&
               config_live_streamer_pad_opacity() == 100 && config_live_streamer_key_opacity() == 100 &&
               !config_live_streamer_compact_keyboard() && config_live_streamer_history() &&
               config_live_streamer_theme() == STREAMER_THEME_LIGHT && config_live_streamer_mouse_trail() &&
               config_live_streamer_privacy() && config_live_streamer_custom_bg() == STREAMER_CUSTOM_BG_DEFAULT);
        g_config = initial; config_load();
        assert(config_editable().streamer_mode == STREAMER_CONTROLLER && config_live_streamer_mode() == STREAMER_CONTROLLER);
        assert(config_editable().streamer_pad_position == STREAMER_POS_BR && config_editable().streamer_pad_size == STREAMER_SIZE_SMALL);
        assert(config_editable().streamer_key_position == STREAMER_POS_BR && config_editable().streamer_key_size == STREAMER_SIZE_LARGE);
        assert(config_editable().streamer_pad_opacity == 100 && config_editable().streamer_key_opacity == 100);
        assert(!config_editable().streamer_compact_keyboard && config_editable().streamer_history);
        assert(config_editable().streamer_theme == STREAMER_THEME_LIGHT && config_editable().streamer_mouse_trail &&
               config_editable().streamer_privacy);
        remove(streamer_path);
        set_env("MHGU_CONFIG", path);
        g_config = initial; config_load();
    }
    {   // [Multiplayer] AcceptModdedDamage: off by default, an environment override, and a hot INI setting
        char accept_path[1200];
        snprintf(accept_path, sizeof accept_path, "%s.accept", path);
        remove(accept_path);
        FILE *af = fopen(accept_path, "wb"); assert(af);
        fputs("[Multiplayer]\r\nAcceptModdedDamage = Off\r\n", af); fclose(af);
        set_env("MHGU_CONFIG", accept_path);
        set_env("MHGU_ACCEPT_MODDED_DAMAGE", "1");
        g_config = initial; config_load();
        assert(config_live_accept_modded_damage());
        set_env("MHGU_ACCEPT_MODDED_DAMAGE", "");
        g_config = initial; config_load();
        Config ac = config_editable();
        assert(!config_live_accept_modded_damage() && ac.accept_modded_damage == 0);
        ac.accept_modded_damage = 1;
        assert(config_save(&ac, error, sizeof error) && config_live_accept_modded_damage() &&
               !config_restart_key("AcceptModdedDamage"));
        char accept_help[2048];
        assert(config_help("AcceptModdedDamage", accept_help, sizeof accept_help) &&
               strstr(accept_help, "Default: Off"));
        g_config = initial; config_load();
        assert(config_live_accept_modded_damage() && config_editable().accept_modded_damage == 1);
        remove(accept_path);
        set_env("MHGU_CONFIG", path);
        g_config = initial; config_load();
    }
    {   // [Multiplayer] LateJoin: on by default, hot, and its help is the default ini's comment (late join + plugin)
        char late_path[1200];
        snprintf(late_path, sizeof late_path, "%s.late", path);
        remove(late_path);
        FILE *lf = fopen(late_path, "wb"); assert(lf);
        fputs("[Multiplayer]\r\nLateJoin = On\r\n", lf); fclose(lf);
        set_env("MHGU_CONFIG", late_path);
        g_config = initial; config_load();
        assert(config_live_late_join() && config_editable().late_join == 1);
        Config lc = config_editable();
        lc.late_join = 0;
        assert(config_save(&lc, error, sizeof error) && !config_live_late_join() &&
               !config_live_allow_live_join() && !config_restart_key("LateJoin"));
        char late_help[2048];
        assert(config_help("LateJoin", late_help, sizeof late_help) &&
               strstr(late_help, "Late Join Forge plugin") && strstr(late_help, "Default: On"));
        g_config = initial; config_load();
        assert(!config_live_late_join() && config_editable().late_join == 0);
        remove(late_path);
        set_env("MHGU_CONFIG", path);
        g_config = initial; config_load();
    }
    puts("PASS: INI round trip, Auto/Desktop, environment overrides, comments/unknown keys, duplicate aliases, quest removal, invalid input, atomic write failure, live volume and English/Spanish, icons, hot settings, keybinds and restart classification, a new player's menu language, AcceptModdedDamage, LateJoin.");
    return 0;
}
