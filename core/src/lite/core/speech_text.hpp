// Turning a streamed reply into speakable sentences, feelings and actions (the main project's
// core/companion/speech_text.py, ported; its family.py softening and characters.py persona split with it).
//
// The language model is asked to mark feelings with a tag such as [happy] and to ask for timers and alarms with
// tags such as [timer 5m tea] or [alarm 07:30 wake up]. Tags are taken out of what is said and returned
// separately. The text is cut into sentences as it arrives, so the voice can start on the first sentence while the
// rest is still being written. Positions and lengths count characters as Standard's do (Unicode code points), so
// the sentences come out the same, however the reply is cut into pieces (checked against a recording of
// Standard's own, fixtures/speech_text.json).
#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace lite::core {

extern const std::vector<std::string> kEmotions;   // neutral, happy, sad, angry, surprised, embarrassed, thinking
extern const std::vector<std::string> kGestures;   // every gesture in the stage's library

// Something the reply asked for: a gesture, a timer, an alarm, cancelling one, or a web search.
struct Action {
    std::string kind;    // "gesture", "timer", "alarm", "cancel", "search"
    std::string name;    // gesture
    int seconds = 0;     // timer
    std::string time;    // alarm, "07:30"
    std::string label;   // timer, alarm, cancel
    std::string query;   // search
    bool operator==(const Action&) const = default;
};

// One piece to say: its words (perhaps none), the feeling it starts with, and what it asked for.
struct Piece {
    std::string text;
    std::optional<std::string> emotion;
    std::vector<Action> actions;
};

// A tag's meaning: ("emotion", name) or an action; none when it is neither.
struct TagMeaning {
    enum class Kind { Emotion, Action, Drop } kind = Kind::Drop;
    std::string emotion;
    Action action;
};

// The gestures added on this device that the language model may ask for: name -> what it means.
void set_custom_gestures(const std::map<std::string, std::string>& words);

// "5m", "90s", "1h30m", "2 minutes" -> seconds; a bare number is minutes; none otherwise.
std::optional<int> parse_duration(std::string_view text);
// One tag's text -> its meaning, or none.
std::optional<TagMeaning> parse_tag(std::string_view body);
// A stage direction the model wrote on its own ("smiles", "*giggles softly*"): its feeling or gesture, Drop to
// leave it unsaid, or none when it is not one (words between asterisks that are only emphasis).
std::optional<TagMeaning> stage_direction(std::string_view body, bool starred = false);
// What is said aloud: no markdown, emoji or asterisks, spaces tidied.
std::string clean_for_speech(std::string_view text);
// The rules for speaking, listing only the gestures this character can make.
std::string speech_rules(const std::vector<std::string>& gestures);
extern const char* const kSearchRule;

// Family-safe mode's rules, its reminder at the end of the instructions, and its rule for the memory's work.
extern const char* const kFamilyRules;
extern const char* const kFamilyReminder;
extern const char* const kFamilyMemoryRule;
// `text` with strong swearing taken out (the rules should stop it being said at all).
std::string soften(std::string_view text);

// Persona text -> (the instructions, the greeting: its "## Greeting" section, if any).
std::pair<std::string, std::string> split_persona(std::string_view text);

// Feed streamed text in; get pieces out. Each tag applies to the sentence it comes before, however the stream is
// broken up; a feeling tag after some words ends the piece there.
class Splitter {
public:
    std::vector<Piece> feed(std::string_view piece);
    std::vector<Piece> flush();

private:
    struct Tag {
        size_t at;
        TagMeaning meaning;
    };
    std::u32string raw_, text_;
    std::vector<Tag> tags_;
    bool first_ = true;

    void read_tags(bool final);
    bool mid_sentence() const;
    std::optional<std::pair<size_t, size_t>> next_cut(bool final) const;
    Piece take(size_t cut, size_t end);
    std::vector<Piece> pieces(bool final);
};

// UTF-8 <-> code points (invalid bytes are kept as U+FFFD).
std::u32string to_u32(std::string_view s);
std::string to_utf8(std::u32string_view s);

// Python's str.isspace(), str.strip(), and " ".join(text.split()).
bool is_space(char32_t c);
std::string py_strip(std::string_view text);
std::string py_words(std::string_view text);
// A letter, as near as the speech rules need Python's [^\W\d_] (Latin, Greek, Cyrillic, Hebrew, Arabic, the Indic
// scripts, kana, CJK, Hangul); a character in lower case (ASCII and Latin-1, as far as Lite lowers them).
bool py_is_letter(char32_t c);
char32_t py_lower(char32_t c);

}  // namespace lite::core
