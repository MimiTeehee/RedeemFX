-- W Speed Slow-Mo One-Keybind Controller for OBS Studio
-- Triggers the [CapCut] W Speed Slow-Mo Shadertastic filter on a specific source (e.g. Webcam)
-- together with the synced audio Media Source (blue slowed down 50s+ & keyboard typing SFX),
-- then automatically resets the filter to OFF after the shader's smooth transition back to live finishes.

local obs = obslua

local target_source_name = ""
local filter_name        = "[CapCut] W Speed Slow-Mo (Shadertastic)"
local audio_source_name  = ""
local auto_reset_ms      = 4350
local hotkey_id          = obs.OBS_INVALID_HOTKEY_ID

local function set_filter_enabled(enabled)
    if target_source_name == "" or filter_name == "" then
        return
    end
    local src = obs.obs_get_source_by_name(target_source_name)
    if src == nil then
        return
    end
    local flt = obs.obs_source_get_filter_by_name(src, filter_name)
    if flt ~= nil then
        obs.obs_source_set_enabled(flt, enabled)
        obs.obs_source_release(flt)
    end
    obs.obs_source_release(src)
end

local function restart_audio_source()
    if audio_source_name == "" then
        return
    end
    local audio_src = obs.obs_get_source_by_name(audio_source_name)
    if audio_src == nil then
        return
    end
    obs.obs_source_media_restart(audio_src)
    obs.obs_source_release(audio_src)
end

local function stop_audio_source()
    if audio_source_name == "" then
        return
    end
    local audio_src = obs.obs_get_source_by_name(audio_source_name)
    if audio_src == nil then
        return
    end
    obs.obs_source_media_stop(audio_src)
    obs.obs_source_release(audio_src)
end

local function on_auto_reset_timer()
    obs.timer_remove(on_auto_reset_timer)
    set_filter_enabled(false)
end

local function trigger_w_speed(pressed)
    if not pressed then
        return
    end

    obs.timer_remove(on_auto_reset_timer)

    -- Briefly cycle OFF -> ON so Shadertastic's reset_on_show resets effect_time cleanly even if re-triggered
    set_filter_enabled(false)
    set_filter_enabled(true)
    restart_audio_source()

    if auto_reset_ms > 0 then
        obs.timer_add(on_auto_reset_timer, auto_reset_ms)
    end
end

function script_description()
    return "One-keybind trigger for the [CapCut] W Speed Slow-Mo Shadertastic filter + synced 'blue (slowed down)' & typing audio.\n\nBind 'Trigger W Speed Meme' in OBS Settings -> Hotkeys."
end

function script_properties()
    local props = obs.obs_properties_create()

    local src_list = obs.obs_properties_add_list(props, "target_source", "Webcam / Target Source", obs.OBS_COMBO_TYPE_EDITABLE, obs.OBS_COMBO_FORMAT_STRING)
    local audio_list = obs.obs_properties_add_list(props, "audio_source", "Audio Media Source (w_speed_meme_audio.mp3)", obs.OBS_COMBO_TYPE_EDITABLE, obs.OBS_COMBO_FORMAT_STRING)

    local sources = obs.obs_enum_sources()
    if sources ~= nil then
        for _, src in ipairs(sources) do
            local name = obs.obs_source_get_name(src)
            local sid = obs.obs_source_get_unversioned_id(src)
            obs.obs_property_list_add_string(src_list, name, name)
            if sid == "ffmpeg_source" then
                obs.obs_property_list_add_string(audio_list, name, name)
            end
        end
        obs.source_list_release(sources)
    end

    obs.obs_properties_add_text(props, "filter_name", "Shadertastic Filter Name", obs.OBS_TEXT_DEFAULT)
    obs.obs_properties_add_int(props, "auto_reset_ms", "Auto-Reset Filter After (ms, 0=stay on)", 0, 20000, 50)
    obs.obs_properties_add_button(props, "test_btn", "Test Trigger Now", function()
        trigger_w_speed(true)
        return false
    end)

    return props
end

function script_defaults(settings)
    obs.obs_data_set_default_string(settings, "filter_name", "[CapCut] W Speed Slow-Mo (Shadertastic)")
    obs.obs_data_set_default_int(settings, "auto_reset_ms", 4350)
end

function script_update(settings)
    target_source_name = obs.obs_data_get_string(settings, "target_source")
    filter_name        = obs.obs_data_get_string(settings, "filter_name")
    audio_source_name  = obs.obs_data_get_string(settings, "audio_source")
    auto_reset_ms      = obs.obs_data_get_int(settings, "auto_reset_ms")
end

function script_load(settings)
    hotkey_id = obs.obs_hotkey_register_frontend("w_speed_meme_trigger", "Trigger W Speed Meme", trigger_w_speed)
    local hotkey_save_array = obs.obs_data_get_array(settings, "w_speed_meme_trigger")
    obs.obs_hotkey_load(hotkey_id, hotkey_save_array)
    obs.obs_data_array_release(hotkey_save_array)
end

function script_save(settings)
    local hotkey_save_array = obs.obs_hotkey_save(hotkey_id)
    obs.obs_data_set_array(settings, "w_speed_meme_trigger", hotkey_save_array)
    obs.obs_data_array_release(hotkey_save_array)
end

function script_unload()
    obs.timer_remove(on_auto_reset_timer)
    stop_audio_source()
end
