// The device: what joins Lite's parts together (the main project's core/companion/device.py, for what Lite has so
// far). It keeps the settings, the keys, the characters and their memories on the card; builds the AI services the
// settings choose, with the buyer's keys; makes the conversation for the character on the screen (its persona, its
// voice, its memory) and listening (the board's own model, or a service); and brings a character's memory up to date
// in the background once a reply is over.
//
// The board's own parts (the speaker, the network, the stage, the board's listening model) are handed to it, so the
// same device runs in the tests with stand-ins, in lite-host on a computer, and on the board.
#pragma once

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "lite/core/audio.hpp"
#include "lite/core/cards.hpp"
#include "lite/core/characters.hpp"
#include "lite/core/cloning.hpp"
#include "lite/core/conversation.hpp"
#include "lite/core/day.hpp"
#include "lite/core/listen.hpp"
#include "lite/core/listening.hpp"
#include "lite/core/llm.hpp"
#include "lite/core/backgrounds.hpp"
#include "lite/core/memory.hpp"
#include "lite/core/motions.hpp"
#include "lite/core/overlays.hpp"
#include "lite/core/net.hpp"
#include "lite/core/onboard.hpp"
#include "lite/core/pico_voice.hpp"
#include "lite/core/settings.hpp"
#include "lite/core/stage_link.hpp"
#include "lite/core/updates.hpp"
#include "lite/core/voice.hpp"
#include "lite/core/wakeword.hpp"
#include "lite/core/weather.hpp"
#include "lite/core/wifi.hpp"

namespace lite::core {

constexpr double kMemoryTemperature = 0.3;   // the background memory work: summing up, memories, the diary
constexpr int kMemoryMaxTokens = 700;
constexpr double kMemoryRetry = 15 * 60;     // after the model failed at it, not again for a while

class Device {
public:
    struct Parts {
        std::string data;                  // the card's folder for the device's own files
        Secrets* secrets = nullptr;
        Net* net = nullptr;
        Speaker* speaker = nullptr;
        StageLink* stage = nullptr;
        OnBoardListener* board = nullptr;  // the board's own listening model, if it is loaded
        std::span<const uint8_t> places;    // Standard's list of towns, gzipped (built into the firmware; none: no search)
        std::vector<std::string_view> zones;   // the time zone tables' text (zone1970.tab, zone.tab)
        std::string version = "lite";
        // DejaVu Sans and Sans Bold (built into the firmware), and where the pictures over the character are left for
        // the stage: without both, nothing is shown over the character.
        std::span<const uint8_t> font, font_bold;
        OverlayShelf* shelf = nullptr;
        // The microSD card's own files (card/ in the repository): the built-in background pictures and the board's
        // own voice (voice/) among them.
        std::string card;
        // The board's Wi-Fi (none on a computer), and its serial number (the setup hotspot is named after its end).
        Wifi* wifi = nullptr;
        std::string serial;
        // Software updates (updates.hpp): the board's two firmware slots (none on a computer), the maker's public key
        // (PEM, built into the firmware) and where updates are published. `version` is then the firmware's own ("0":
        // a development build, which every published update is newer than).
        updates::Installer* installer = nullptr;
        std::string update_key;
        std::string update_address = updates::kAddress;
    };
    explicit Device(Parts parts);
    ~Device();

    Settings settings;
    Characters characters;
    Secrets& secrets() { return *p_.secrets; }

    // What happens, for the settings page: the conversation's and listening's events, "memory", "error", "device".
    std::function<void(std::string_view kind, const std::string& data)> on_event;
    std::function<double()> clock;   // seconds since 1970 (fixed in tests)
    std::function<std::string()> today;   // the day's date, "YYYY-MM-DD" (fixed in tests)

    // The character on the screen: the one chosen, else the first installed.
    std::string active_id();
    bool activate(const std::string& id, std::string& why);
    CharacterMemory& memory(const std::string& id);

    // The services the settings choose, with the keys; null (and why) when one is not chosen or cannot be made.
    std::unique_ptr<LanguageModel> build_llm(std::string& why, bool for_memory = false);
    std::unique_ptr<Voice> build_voice(std::string& why, const std::string& voice = "", const std::string& provider = "");
    Listener::Recognise recogniser();

    // The settings page's "Save and test" for "llm", "tts" or "stt" (Standard's tests: a short reply, a word spoken,
    // a second of silence heard): ok and what happened, or why not. And its lists of the account's models and voices.
    Outcome test(std::string_view which, std::string& message);
    Outcome models(std::vector<std::string>& names);
    Outcome voices(const std::string& provider, std::vector<VoiceChoice>& found);
    // Clone a voice from a recording, in the buyer's account on a cloning service (cloning.hpp, with the key kept for
    // it): the new voice's id, or how it failed.
    Outcome clone_voice(const cloning::Service& service, std::string_view name, std::string_view sample,
                        std::string_view language, std::string& voice_id);

    // Words typed or heard: replied to (false, with why, when there is no conversation yet).
    bool say(std::string_view text, std::string& why);
    void interrupt();
    void button();
    // The button held (Standard's button_down and button_up; the board has no button: its touch screen stands in for
    // it). While it is held the screen says what letting go will do: before 2 s a press; from 2 s the microphone off
    // (or on); from 7 s nothing; from 12 s a setup reset (the Wi-Fi and the settings-page password forgotten,
    // characters and keys kept, and the device starting again).
    struct ButtonTiming {
        double mute = 2, warn = 7, reset = 12;   // Standard's MUTE_HOLD, RESET_WARN, RESET_HOLD
        double restart_after = 2;               // the reset's card shown this long before the restart
    } button_timing;
    void button_down();
    void button_up(double held);
    void setup_reset();
    std::function<void()> restart;   // the board starts again (none on a computer)
    // The microphone's 20 ms frames.
    void frame(std::span<const int16_t> samples);
    // The settings or the character changed: the conversation is made again when next needed.
    void changed();
    bool busy();
    std::string state();

    // ----- the owner's day (Standard's device.py): timers and alarms asked for in a reply, daily wake-ups, and the
    // character saying so itself, again and a little louder each time, until someone answers.
    struct Timer {
        std::string label;
        double due = 0;
        std::string kind;   // "timer" or "alarm"
    };
    // A timer, an alarm, or cancelling them, asked for in a reply.
    void action(const Action& action);
    // Ring each timer and alarm whose time has come, and each daily wake-up due (Standard's wake_step): the day's own
    // thread does this every few seconds once started; tests call it with the time.
    void day_step(double now);
    // Someone answered (spoke, or pressed the button): every alarm ringing stops. Whether one was.
    bool stop_ringing(std::string_view why = "stopped");
    // Cancel a timer or alarm set by voice, by its label. False when there is none.
    bool cancel_timer(const std::string& label);
    // Ring a wake-up now, once (the settings page's "Try it"). False when one is ringing already.
    bool try_wake_up();
    std::vector<Timer> timers();          // set by voice, soonest first
    std::vector<std::string> ringing();   // ringing now, or waiting to
    day::Ringing ring_timing;             // how often and how long (Standard's; shorter in tests)
    // What shows over the character, and the screen at night (Standard's device.py): the clock over the character
    // while nobody is talking (or always), with the date and the weather; the screen dimmed or dark in the night's
    // hours once nothing has happened for a while. The day's own thread steps both every few seconds; tests call them
    // with the time. clock_step returns what the clock shows ("" for nothing); screen_step the screen's mode.
    std::string clock_step(double now);
    std::string screen_step(double now);
    // Someone is there (the button, speech, an alarm): a sleeping screen wakes.
    void activity();
    std::string screen_mode();
    // The stage's events (its "ready" when it starts again: nothing over the character, the screen lit).
    void stage_event(std::string_view line);
    // The picture behind the character (Standard's backgrounds): the store of pictures; what the stage draws behind a
    // character now; told to the stage when it changes (show_background), and, while nobody is talking, as the time
    // of day or the photo frame moves on (background_step, every few seconds on the day's thread).
    backgrounds::Store& backgrounds() { return *backgrounds_; }
    json::Value background_spec(const std::string& id, double t);
    bool show_background(bool force = false);
    bool background_step(double t);
    // How bright the board's backlight is, 0 to 1 (none on a computer).
    std::function<void(double)> backlight;
    // The board's clock's time zone, as the POSIX rule its C library reads (posix_zone): given at start
    // (apply_timezone) and whenever the owner's time zone changes. None on a computer, whose own zone answers.
    std::function<void(std::string_view rule)> set_clock_zone;
    void apply_timezone();
    overlays::Manager* overlays() { return overlays_.get(); }
    // Someone seems to be in the room (the listener heard speech-like sound while nobody was talking with it): the
    // character may speak first (settings "speak_first", Standard's greet), on the ringing thread, when nothing
    // rings. Returns at once.
    void someone_near();
    double answer_window = 30;   // how long it listens for an answer after speaking first (Standard's)
    // Gestures changed or added on this device (Standard's custom motions, motions.hpp): kept on the card, given to
    // the stage whenever it starts, and told to the language model with what each means.
    motions::CustomMotions& motions() { return motions_; }
    StageLink* stage() { return p_.stage; }
    const std::string& card_folder() const { return p_.card; }
    // The device's address on the home network, for the links a phone opens (the board's Wi-Fi address; none known
    // on a computer unless told).
    std::function<std::string()> lan_address;
    // ----- Wi-Fi (Standard's network_watch and join_wifi): kept on a network, the setup hotspot opened while there is
    // none, and the screen saying what to do meanwhile (cards.hpp). The board starts the watch once its Wi-Fi is up.
    struct NetworkTiming {
        double wait = 40;    // with no network this long after starting, the hotspot opens
        double retry = 180;  // with a network joined before, the hotspot closes this often to try it again...
        double busy = 120;   // ...unless the settings page was used this recently, through the hotspot
        double poll = 2;
    } network_timing;
    void start_network();
    bool has_wifi() const { return p_.wifi != nullptr; }
    // The settings page's Wi-Fi section: whether connected, the address, whether the hotspot is open, the networks.
    json::Value wifi_status();
    // Join the owner's network (Standard's words when it cannot); the hotspot again, and its card, if it fails.
    bool join_wifi(const std::string& ssid, const std::string& password, std::string& why);
    void used();   // the settings page was used just now
    // A message on the screen in place of the character (cards.hpp), or none.
    void show_card(const cards::Card& card);
    void hide_card();

    // The UDP ports for a face-tracking app (Copy me): -1 for the app's own (tests choose others).
    int app_port = -1, phone_port = -1;
    void use_custom_motions();
    // Tell the stage the character's temperament and the gestures it never makes by itself, and the conversation how
    // many gestures go with its words (Standard's use_character_motion). The active character's when none is named.
    void use_character_motion(std::string id = "");
    // What the screen shows for a character. A key that changes when it must load the character again (another one,
    // its puppet replaced, its movement settings saved: show_again, Standard's show_character), so the screen can look
    // once a second without reading the puppet. And its movement settings: the character file's own
    // (visual/puppet.map.json) with the owner's over them (Standard's, saved for it on this device: a control set to
    // null is switched off); without the owner's, the file's own alone.
    std::string stage_key(const std::string& id);
    json::Value movement_map(const std::string& id, bool with_owners = true);
    // How much of the character the screen shows, chosen for it on the settings page (kShots; L-020): the whole
    // figure until then, as Standard shows a 2D character.
    std::string shot(const std::string& id);
    void show_again();
    // Tell the stage the local time of day (the character is sleepy at night): when it starts, and every ten minutes
    // on the day's thread (Standard's tell_the_time).
    void tell_the_time(double t);
    // What the character is doing, for the settings page's Animation tab (Standard's): the stage's latest heartbeat
    // (its state, mood, gestures and the parts they hold, the budget, the drives, its speed) and its latest gestures,
    // with those skipped and why ({"status": ..., "log": [...]}).
    json::Value animation();
    // The wake word (Standard's wake_words and status): the words it listens for now (none when it is off), and
    // for the page whether it is ready, and why not.
    std::vector<std::string> wake_words();
    json::Value wake_status();
    // The weather (Standard's weather.py), for the page, the character and a wake-up; the device's time zone (the
    // setting the page sets from the phone's; else, on a computer, the computer's).
    const std::string& data_folder() const { return p_.data; }
    weather::Weather& weather() { return *weather_; }
    weather::Places& places() { return *places_; }
    const std::vector<std::string_view>& zones() const { return p_.zones; }
    std::string timezone();
    bool set_timezone(const std::string& zone, std::string& why);
    // The weather summed up, fetched first if it is due (a wake-up's first call, the page's "Check"); or null.
    json::Value weather_now();
    // What the page's Your day shows (Standard's day status).
    json::Value day_status();
    // What is special about today for a character (Standard's specials), and what it is told about today.
    std::vector<day::Special> specials(double now, const std::string& id);
    std::string today_text(double now);

    // Bring a character's memory up to date if anything is due (Standard's keep_memory): a conversation that is over
    // summed up with its memories, the early part of a long one, the diary. The active character's when none is
    // named. In the background, one piece of work at a time, never while the character talks, and after the model
    // failed at it not again for a while; or now, when asked to wait (tests). Besides, every character's memory is
    // looked at once a minute (Standard's memory_watch), so a conversation gone quiet is summed up on time.
    void keep_memory(const std::string& id = "", bool wait = false);
    // ----- software updates (Standard's install_update and update_step, docs/32-updates.md): looked for twice a day
    // and installed at night (2 to 5 am) when nobody has talked for half an hour, or when the owner asks; the board
    // then starts again on the new version, and keeps it once it has run properly for a while.
    updates::Updates& updates() { return *updates_; }
    struct UpdateTiming {
        double first = 600, spread = 600;   // the first look this long after starting, plus up to `spread` more
        double every = 1800;                // then this often (Standard's update_watch)
        double healthy = 30;                // a new version running this long is kept
    } update_timing;
    // What updating is doing now: "" (nothing), "downloading" or "installing".
    std::string updating();
    // Fetch the update (if not yet) and install it; the board then starts again on it. False, with why.
    bool install_update(std::string& why);
    void request_install();   // the same, on the updates' own thread (the page's "Install the update")
    // The version before, from the next start (the board starts again at once). False, with why.
    bool go_back(std::string& why);
    // One pass of keeping the software up to date (Standard's update_step): "found", "installing", "downloaded",
    // "waiting", or "" (nothing to do, or it failed).
    std::string update_step(double now);

    // Start the background work (the memory's minute watch and a look at the active character's memory now; timers
    // kept from before a restart; the day's own thread; the updates' own): the board and lite-host call it once,
    // after start-up.
    void start();
    void wait();   // until what was started is over: the reply, what was heard, the memory work, the ringing (tests)

private:
    // What talking needs, made together from the settings when first needed and let go of together when they change.
    struct Talk {
        std::unique_ptr<LanguageModel> llm;
        std::unique_ptr<Voice> voice;
        std::unique_ptr<Conversation> conversation;
        std::unique_ptr<Listener> listener;   // created with the conversation; only ~Talk changes it
        std::mutex listener_mutex;            // the conversation's events reach the listener only while it is there
        ~Talk();
    };

    Parts p_;
    PicoEngine pico_;   // the board's own voice, loaded from the card when first chosen (it outlives every voice made)
    std::mutex mutex_;   // guards talk_, why_not_, memories_, memory_retry_
    std::shared_ptr<Talk> talk_;
    std::string why_not_;   // why talking could not be made with these settings (not tried again until they change)
    std::map<std::string, std::unique_ptr<CharacterMemory>> memories_;
    double memory_retry_ = 0;

    // The memory work's own thread.
    std::mutex work_mutex_;
    std::condition_variable work_cv_;
    std::vector<std::string> wanted_;   // characters whose memory to look at ("" is the active one)
    bool working_ = false, closing_ = false;
    std::atomic<bool> stopping_{false};
    std::atomic<unsigned> shown_again_{0};   // how many times the character was to be shown again
    std::thread worker_;

    std::unique_ptr<weather::Places> places_;
    std::unique_ptr<weather::Weather> weather_;
    overlays::Fonts fonts_;
    std::unique_ptr<overlays::Manager> overlays_;
    std::unique_ptr<backgrounds::Store> backgrounds_;
    std::mutex background_mutex_;
    std::optional<std::string> background_sent_;   // the spec last sent, as JSON (none: not yet)
    std::mutex screen_mutex_;   // guards what follows
    std::string screen_mode_ = "on";
    double last_activity_ = 0;
    std::string clock_key_;     // what the clock shows now ("" for nothing)
    json::Value applied_;       // the settings last put in effect, to see what a change changed
    // The wake word's listener, made again only when its words or how readily it hears them change (Standard's
    // reload_wake); shared with the listener that uses it.
    motions::CustomMotions motions_;
    std::mutex animation_mutex_;
    json::Value animation_status_;
    std::deque<json::Value> gesture_log_;   // the latest 60
    std::mutex wake_mutex_;
    std::shared_ptr<wakeword::Spotter> wake_;
    std::string wake_key_;
    std::shared_ptr<wakeword::Spotter> wake_spotter();
    bool quiet();
    void caption(const std::string& text);
    void set_screen(const std::string& mode);
    void settings_changed();
    bool weather_wanted_ = false;   // a fetch asked for in the background (guarded by work_mutex_)
    void want_weather();

    // The day's own thread (timers and wake-ups due), and the ringing's (one alarm at a time, the others waiting).
    struct Ring {
        std::string label, kind;
        int times = 0;   // 0: as the settings say
    };
    std::mutex hold_mutex_;   // the button's hold: its hints, or a setup reset's wait, on a thread of their own
    std::condition_variable hold_cv_;
    bool hold_cancel_ = false;
    std::thread hold_thread_;
    void stop_hold();
    bool hold_wait(double seconds);   // false once cancelled

    std::mutex network_mutex_;   // guards what follows
    std::condition_variable network_cv_;
    std::optional<std::pair<std::string, std::string>> hotspot_;   // the setup hotspot's name and password, while open
    bool network_stop_ = false, card_shown_ = false;
    cards::Card card_;   // the card on the screen, shown again on a stage that starts again
    std::thread network_thread_;
    std::atomic<double> last_use_{-1e18};   // when the page was last used (a steady clock's seconds): never yet
    void network_watch();
    void network_connected();
    bool open_hotspot(std::string& why);
    bool network_wait(double seconds);   // false once the device is closing

    std::mutex day_mutex_;   // guards what follows
    std::condition_variable day_cv_, ring_cv_;
    std::map<std::string, Timer> timers_;
    std::deque<Ring> ring_queue_;
    std::vector<std::string> rings_;   // ringing now, or waiting to
    bool answered_ = false, ring_running_ = false;
    bool greet_wanted_ = false, greeting_ = false;
    double last_greeting_ = 0;   // when it last spoke first
    std::thread day_thread_, ring_thread_;
    double told_time_ = 0;   // when the stage was last told the time of day

    std::unique_ptr<updates::Updates> updates_;
    std::mutex update_mutex_;   // guards what follows
    std::condition_variable update_cv_;
    bool update_stop_ = false, install_wanted_ = false, update_poked_ = false;
    double restart_due_ = 0;   // when the board is to start again (a steady clock's seconds), after installing or going back
    std::atomic<int> updating_{0};   // 0 nothing, 1 downloading, 2 installing
    std::thread update_thread_;
    void update_loop();
    void restart_soon();

    void schedule(const std::string& label, double due, const std::string& kind);
    void ring(const std::string& label, std::string kind, int times = 0);
    void save_timers();
    void restore_timers();
    void day_loop();
    void ring_loop();
    void ring_one(const Ring& r);
    void greet(double t);
    void ring_call(const Ring& r, int attempt);
    bool say_fixed(const std::string& line);
    bool wait_answer(double seconds);

    double now() const;
    std::shared_ptr<Talk> talk(std::string& why);   // made if need be; null (and why) when it cannot be
    std::shared_ptr<Talk> current();                // as it is now: null when not made
    void emit(std::string_view kind, const std::string& data);
    void conversation_event(Talk* from, std::string_view kind, const std::string& data);
    void memory_loop();
    // One character's memory work; false when the character is talking (to try again shortly).
    bool memory_work(const std::string& id);
};

// A server's base address from what the owner typed ("192.168.1.20", "laptop.local:1234", "http://host:8080/v1"),
// with the usual port and path of its kind, as Standard's providers.local_address; false and why when it is not one.
bool local_address(std::string_view address, std::string_view kind, std::string& out, std::string& why);

}  // namespace lite::core
