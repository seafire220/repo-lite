// The voice services and listening: requests as Standard sends them, replies in the services' own formats cut into
// pieces at awkward places, voice lists, and the key kept out of logs.
#include <cmath>
#include <cstring>

#include "check.hpp"
#include "lite/core/listen.hpp"
#include "lite/core/voice.hpp"
#include "lite/json.hpp"

using namespace lite;
using namespace lite::core;

namespace {

// A tone's samples, and the same as little-endian bytes.
std::vector<int16_t> tone(size_t n) {
    std::vector<int16_t> out(n);
    for (size_t i = 0; i < n; ++i) out[i] = static_cast<int16_t>(12000.0 * std::sin(0.05 * static_cast<double>(i)) - (i % 7));
    return out;
}

std::string bytes_of(const std::vector<int16_t>& samples) {
    std::string out;
    for (int16_t s : samples) {
        out += static_cast<char>(static_cast<uint16_t>(s) & 255);
        out += static_cast<char>(static_cast<uint16_t>(s) >> 8);
    }
    return out;
}

std::string base64(std::string_view data) {
    static const char* table = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < data.size(); i += 3) {
        uint32_t v = static_cast<uint8_t>(data[i]) << 16 | static_cast<uint8_t>(data[i + 1]) << 8 | static_cast<uint8_t>(data[i + 2]);
        for (int k = 18; k >= 0; k -= 6) out += table[(v >> k) & 63];
    }
    if (i + 1 == data.size()) {
        uint32_t v = static_cast<uint8_t>(data[i]) << 16;
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += "==";
    } else if (i + 2 == data.size()) {
        uint32_t v = static_cast<uint8_t>(data[i]) << 16 | static_cast<uint8_t>(data[i + 1]) << 8;
        out += table[(v >> 18) & 63];
        out += table[(v >> 12) & 63];
        out += table[(v >> 6) & 63];
        out += '=';
    }
    return out;
}

std::string hex(std::string_view data) {
    static const char* digits = "0123456789abcdef";
    std::string out;
    for (unsigned char c : data) {
        out += digits[c >> 4];
        out += digits[c & 15];
    }
    return out;
}

// Feed a reply in pieces of `size` bytes; returns the sound and the outcome.
std::pair<std::vector<int16_t>, Outcome> play(Voice& v, std::string_view reply, size_t size) {
    std::vector<int16_t> sound;
    auto sink = [&](std::span<const int16_t> s) { sound.insert(sound.end(), s.begin(), s.end()); };
    v.begin();
    for (size_t at = 0; at < reply.size(); at += size)
        if (!v.feed(reply.substr(at, size), sink)) break;
    Outcome o = v.finish(sink);
    return {sound, o};
}

std::string header(const Request& r, std::string_view name) {
    for (const auto& [k, v] : r.headers)
        if (k == name) return v;
    return "";
}

json::Value body_of(const Request& r) {
    json::Value v;
    json::parse(r.body, v);
    return v;
}

}  // namespace

TEST(voice_every_service_asks_as_standard_does) {
    const std::string key = "sk-SECRET-123";
    Request r;
    Outcome why;
    struct Case {
        const char* service;
        const char* url_start;
        const char* key_header;
        const char* key_value;
    };
    const Case cases[] = {
        {"elevenlabs", "https://api.elevenlabs.io/v1/text-to-speech/voice%201/stream?output_format=pcm_24000", "xi-api-key", "sk-SECRET-123"},
        {"cartesia", "https://api.cartesia.ai/tts/bytes", "Authorization", "Bearer sk-SECRET-123"},
        {"fishaudio", "https://api.fish.audio/v1/tts", "Authorization", "Bearer sk-SECRET-123"},
        {"inworld", "https://api.inworld.ai/tts/v1/voice:stream", "Authorization", "Basic sk-SECRET-123"},
        {"minimax", "https://api.minimax.io/v1/t2a_v2", "Authorization", "Bearer sk-SECRET-123"},
        {"deepgram", "https://api.deepgram.com/v1/speak?model=voice%201&encoding=linear16&container=none&sample_rate=24000",
         "Authorization", "Token sk-SECRET-123"},
        {"google", "https://texttospeech.googleapis.com/v1/text:synthesize", "X-Goog-Api-Key", "sk-SECRET-123"},
        {"openai", "https://api.openai.com/v1/audio/speech", "Authorization", "Bearer sk-SECRET-123"},
        {"groq", "https://api.groq.com/openai/v1/audio/speech", "Authorization", "Bearer sk-SECRET-123"},
    };
    for (const Case& c : cases) {
        auto v = make_voice(c.service, key, "voice 1", c.service == std::string("groq") ? "playai-tts" : "");
        REQUIRE(v);
        CHECK(v->request("Hello, \"you\".", r, why));
        if (r.url != c.url_start) std::fprintf(stderr, "  %s: %s\n", c.service, r.url.c_str());
        CHECK(r.url == c.url_start);
        CHECK(header(r, c.key_header) == c.key_value);
        CHECK(r.describe().find("SECRET") == std::string::npos);   // the only text about a request for logs
        CHECK(r.body.find("SECRET") == std::string::npos);
        CHECK(body_of(r).is_object());
        CHECK(r.body.find("Hello, \\\"you\\\".") != std::string::npos);
    }
    // Each asks for 24 kHz 16-bit sound in its own words.
    auto body = [&](const char* service) {
        auto v = make_voice(service, key, "v");
        v->request("Hi", r, why);
        return body_of(r);
    };
    CHECK(body("openai")["model"].string() == "gpt-4o-mini-tts");    // OpenAI's own model unless another is named
    CHECK(body("openai")["response_format"].string() == "pcm");
    CHECK(body("cartesia")["output_format"]["encoding"].string() == "pcm_s16le");
    CHECK(body("cartesia")["output_format"]["sample_rate"].number() == 24000);
    CHECK(body("cartesia")["model_id"].string() == "sonic-3.6");
    CHECK(body("fishaudio")["format"].string() == "pcm");
    CHECK(body("inworld")["audioConfig"]["audioEncoding"].string() == "PCM");
    CHECK(body("inworld")["modelId"].string() == "inworld-tts-2");
    CHECK(body("minimax")["audio_setting"]["format"].string() == "pcm");
    CHECK(body("minimax")["output_format"].string() == "hex");
    CHECK(body("elevenlabs")["model_id"].string() == "eleven_flash_v2_5");
    CHECK(body("google")["audioConfig"]["audioEncoding"].string() == "LINEAR16");
    // Google takes the language from the voice's name; Deepgram's Flux voices go to its newest API.
    auto g = make_voice("google", key, "en-GB-Chirp3-HD-Puck");
    g->request("Hi", r, why);
    CHECK(body_of(r)["voice"]["languageCode"].string() == "en-GB");
    auto d = make_voice("deepgram", key, "");
    d->request("Hi", r, why);
    CHECK(r.url.rfind("https://api.deepgram.com/v2/speak?model=flux-hannah-en", 0) == 0);
    // A key given with its scheme keeps it.
    auto c = make_voice("cartesia", "Bearer sk-x", "v");
    c->request("Hi", r, why);
    CHECK(header(r, "Authorization") == "Bearer sk-x");
    // A custom service at its own address; no key, no Authorization.
    auto own = make_voice("custom", "", "af_heart", "kokoro", "http://192.168.1.20:8880/v1/");
    CHECK(own->request("Hi", r, why));
    CHECK(r.url == "http://192.168.1.20:8880/v1/audio/speech");
    CHECK(header(r, "Authorization").empty());
    CHECK(!make_voice("nobody", key, "v"));
}

TEST(voice_refuses_to_ask_without_a_key_or_voice) {
    Request r;
    Outcome why;
    for (const char* service : {"elevenlabs", "cartesia", "fishaudio", "inworld", "minimax"}) {
        CHECK(!make_voice(service, "", "v")->request("Hi", r, why));
        CHECK(why.message.find("key") != std::string::npos);
        CHECK(!make_voice(service, "k", "")->request("Hi", r, why));
        CHECK(why.message.find("voice") != std::string::npos);
    }
    CHECK(!make_voice("deepgram", "", "")->request("Hi", r, why));
    CHECK(!make_voice("google", "", "")->request("Hi", r, why));
    CHECK(!make_voice("custom", "", "v", "m", "")->request("Hi", r, why));   // no address
    CHECK(make_voice("deepgram", "k", "")->request("Hi", r, why));          // a default voice
    CHECK(make_voice("google", "k", "")->request("Hi", r, why));
}

TEST(voice_raw_sound_arrives_whole_however_it_is_cut) {
    auto samples = tone(3001);
    std::string reply = bytes_of(samples);
    for (const char* service : {"openai", "elevenlabs", "cartesia", "fishaudio", "deepgram"}) {
        auto v = make_voice(service, "k", "v");
        for (size_t size : {1u, 3u, 4800u, 100000u}) {
            auto [sound, outcome] = play(*v, reply, size);
            CHECK(outcome.ok);
            CHECK(sound == samples);
        }
    }
}

TEST(voice_inworld_reads_lines_of_base64_and_its_errors) {
    auto samples = tone(2400);
    std::string pcm = bytes_of(samples);
    std::string reply = "{\"result\":{\"audioContent\":\"" + base64(pcm.substr(0, 1001)) + "\"}}\n\n" +
                        "{\"result\":{\"audioContent\":\"" + base64(pcm.substr(1001)) + "\",\"timestampInfo\":{}}}\n";
    auto v = make_voice("inworld", "k", "v");
    for (size_t size : {1u, 7u, 100000u}) {
        auto [sound, outcome] = play(*v, reply, size);
        CHECK(outcome.ok);
        CHECK(sound == samples);
    }
    // An error line stops the reply; the service's codes for busy or unavailable may be tried again.
    std::string failing = "{\"result\":{\"audioContent\":\"" + base64(pcm.substr(0, 200)) + "\"}}\n" +
                          "{\"error\":{\"code\":14,\"message\":\"The service is unavailable\"}}\n" +
                          "{\"result\":{\"audioContent\":\"" + base64(pcm.substr(200, 200)) + "\"}}\n";
    auto [sound, outcome] = play(*v, failing, 9);
    CHECK(!outcome.ok && outcome.retry);
    CHECK(outcome.message == "Inworld AI: The service is unavailable");
    CHECK(sound.size() == 100);
}

TEST(voice_minimax_reads_hex_events_once_and_its_refusals) {
    auto samples = tone(1500);
    std::string pcm = bytes_of(samples);
    std::string a = hex(pcm.substr(0, 1200)), b = hex(pcm.substr(1200));
    std::string events = "data: {\"data\":{\"audio\":\"" + a + "\",\"status\":1},\"base_resp\":{\"status_code\":0}}\n\n" +
                         "data: {\"data\":{\"audio\":\"" + b + "\",\"status\":1}}\n\n" +
                         // the aggregated repeat of everything, at the end: not played twice
                         "data: {\"data\":{\"audio\":\"" + a + b + "\",\"status\":2}}\n\n";
    auto v = make_voice("minimax", "k", "v");
    for (size_t size : {1u, 13u, 100000u}) {
        auto [sound, outcome] = play(*v, events, size);
        CHECK(outcome.ok);
        CHECK(sound == samples);
    }
    // Some accounts answer with one JSON object.
    auto [whole, ok] = play(*v, "{\"data\":{\"audio\":\"" + a + b + "\",\"status\":2},\"base_resp\":{\"status_code\":0}}", 5);
    CHECK(ok.ok && whole == samples);
    // A refusal inside a 200 reply.
    auto [none, refused] = play(*v, "data: {\"base_resp\":{\"status_code\":1004,\"status_msg\":\"auth failed\"}}\n\n", 4);
    CHECK(!refused.ok && !refused.retry);
    CHECK(refused.message.find("refused the key") != std::string::npos);
    auto [busy, limited] = play(*v, "{\"base_resp\":{\"status_code\":1002,\"status_msg\":\"rate limit\"}}", 4);
    CHECK(!limited.ok && limited.retry);
    CHECK(none.empty() && busy.empty());
}

TEST(voice_google_takes_the_samples_out_of_its_wav) {
    auto samples = tone(4801);
    std::string wav = wav_file(samples, 24000);
    std::string reply = "{\"audioContent\":\"" + base64(wav) + "\"}";
    auto v = make_voice("google", "k", "");
    auto [sound, outcome] = play(*v, reply, 11);
    CHECK(outcome.ok);
    CHECK(sound == samples);
    auto [wrong, refused] = play(*v, "{\"audioContent\":\"" + base64(wav_file(samples, 16000)) + "\"}", 50);
    CHECK(!refused.ok);
    CHECK(refused.message.find("16000 Hz") != std::string::npos);
    auto [nothing, unread] = play(*v, "{\"audio\":1}", 3);
    CHECK(!unread.ok && nothing.empty());
}

TEST(voice_lists_come_as_standard_lists_them) {
    auto names = [](const std::vector<VoiceChoice>& list) {
        std::string out;
        for (const auto& c : list) out += c.id + "=" + c.name + ";";
        return out;
    };
    auto eleven = make_voice("elevenlabs", "k", "");
    CHECK(eleven->voice_list_requests().size() == 1 && eleven->voice_list_requests()[0].method == "GET");
    CHECK(names(eleven->voice_list({R"({"voices":[{"voice_id":"a","name":"Ann","category":"premade"},)"
                                    R"({"voice_id":"b","name":"Mine","category":"cloned"},{"name":"no id"}]})"})) ==
          "b=Mine (cloned);a=Ann;");
    auto cartesia = make_voice("cartesia", "k", "");
    CHECK(cartesia->voice_list_requests().size() == 2);
    CHECK(names(cartesia->voice_list({R"({"data":[{"id":"x","name":"Mine","is_owner":true}]})",
                                      R"([{"id":"x","name":"Mine","is_owner":true},{"id":"y","name":"Theirs"}])"})) ==
          "x=Mine (yours);y=Theirs;");
    auto fish = make_voice("fishaudio", "k", "");
    CHECK(names(fish->voice_list({R"({"items":[{"_id":"m","title":"Mine"}]})",
                                  R"({"items":[{"_id":"m","title":"Mine"},{"id":"p","title":"Popular"}]})"})) ==
          "m=Mine (yours);p=Popular;");
    auto inworld = make_voice("inworld", "k", "");
    CHECK(names(inworld->voice_list({R"({"voices":[{"voiceId":"Ashley","displayName":"Ashley"},)"
                                     R"({"voiceId":"me","displayName":"Me","source":"IVC"}]})"})) == "me=Me (yours);Ashley=Ashley;");
    auto minimax = make_voice("minimax", "k", "");
    CHECK(minimax->voice_list_requests()[0].method == "POST");
    CHECK(names(minimax->voice_list({R"({"system_voice":[{"voice_id":"s1","voice_name":"Calm"}],)"
                                     R"("voice_cloning":[{"voice_id":"c1"}],"voice_generation":[{"voice_id":"g1","voice_name":"Made"}]})"})) ==
          "c1=c1 (cloned);g1=Made (designed);s1=Calm;");
    auto google = make_voice("google", "k", "");
    CHECK(names(google->voice_list({R"({"voices":[{"name":"en-US-Standard-A","ssmlGender":"FEMALE"},)"
                                    R"({"name":"en-GB-Chirp3-HD-Puck","ssmlGender":"MALE"},{"name":"en-US-Studio-O","ssmlGender":"FEMALE"}]})"})) ==
          "en-GB-Chirp3-HD-Puck=Puck (en-GB man, Chirp3 HD);en-US-Studio-O=O (en-US woman, Studio);"
          "en-US-Standard-A=A (en-US woman, Standard);");
    CHECK(make_voice("openai", "k", "v")->voice_list_requests().empty());   // OpenAI's voices are named by hand
    CHECK(eleven->voice_list({""}).empty());                                // a list that failed
}

TEST(voice_codecs_read_what_the_services_send) {
    std::string out, why;
    CHECK(base64_decode("SGVsbG8sIHdvcmxkIQ==", out) && out == "Hello, world!");
    CHECK(base64_decode("SGVsbG8\nsIHdvcmxkIQ", out) && out == "Hello, world!");   // lines and no padding
    CHECK(!base64_decode("SGV*bG8", out));
    CHECK(hex_decode("00ff7F", out) && out == std::string("\x00\xff\x7f", 3));
    CHECK(!hex_decode("abc", out) && !hex_decode("zz", out));
    auto samples = tone(10);
    CHECK(wav_samples(wav_file(samples, 24000), 24000, out, why) && out == bytes_of(samples));
    CHECK(!wav_samples("RIFF0000WAVE", 24000, out, why));
    CHECK(!wav_samples("not a wav file", 24000, out, why));
    // A sound sent as it is made gives no length (0xFFFFFFFF): the rest of the reply is the sound.
    std::string streamed = wav_file(samples, 24000);
    streamed.replace(40, 4, "\xff\xff\xff\xff");
    CHECK(wav_samples(streamed, 24000, out, why) && out == bytes_of(samples));
    // A chunk before the sound whose size is garbled (0xFFFFFFF8, which on the 32-bit chip would add round to the
    // chunk's own start, so the search would never end): not readable, and the search ends.
    std::string garbled = wav_file(samples, 24000);
    garbled.insert(36, std::string("LIST\xf8\xff\xff\xff", 8) + "padding!");
    CHECK(!wav_samples(garbled, 24000, out, why) && why == "the voice service's audio could not be read");
    garbled = wav_file(samples, 24000);
    garbled.insert(36, std::string("LIST\x08\x00\x00\x00", 8) + "padding!");   // the same chunk, sized right
    CHECK(wav_samples(garbled, 24000, out, why) && out == bytes_of(samples));
}

TEST(listen_sends_a_wav_recording_as_standard_does) {
    auto samples = tone(16000);
    auto t = make_transcriber("groq", "gsk_SECRET", "whisper-large-v3-turbo");
    REQUIRE(t);
    Request r;
    Outcome why;
    REQUIRE(t->request(samples, 16000, r, why));
    CHECK(r.url == "https://api.groq.com/openai/v1/audio/transcriptions");
    CHECK(header(r, "Authorization") == "Bearer gsk_SECRET");
    CHECK(r.describe().find("SECRET") == std::string::npos);
    std::string type = header(r, "Content-Type");
    CHECK(type.rfind("multipart/form-data; boundary=", 0) == 0);
    std::string boundary = "--" + type.substr(std::strlen("multipart/form-data; boundary="));
    CHECK(r.body.rfind(boundary + "\r\n", 0) == 0);
    CHECK(r.body.find(wav_file(samples, 16000)) != std::string::npos);
    CHECK(r.body.find("name=\"file\"; filename=\"speech.wav\"\r\nContent-Type: audio/wav") != std::string::npos);
    CHECK(r.body.find("name=\"model\"\r\n\r\nwhisper-large-v3-turbo\r\n") != std::string::npos);
    CHECK(r.body.find("name=\"language\"\r\n\r\nen\r\n") != std::string::npos);
    CHECK(r.body.find("name=\"response_format\"\r\n\r\njson\r\n") != std::string::npos);
    CHECK(r.body.size() > 32000 && r.body.substr(r.body.size() - boundary.size() - 4) == boundary + "--\r\n");
    std::string words;
    CHECK(t->read(200, R"({"text":"  What's the weather like today? "})", words).ok);
    CHECK(words == "What's the weather like today?");
    Outcome refused = t->read(401, R"({"error":{"message":"Invalid API Key"}})", words);
    CHECK(!refused.ok && refused.message.find("refused the key") != std::string::npos);
    CHECK(t->read(429, R"({"error":{"message":"Rate limit reached"}})", words).retry);
    CHECK(!t->read(200, "not json", words).ok);
}

TEST(listen_offers_standards_services_and_the_owners_computer) {
    const auto& all = listening_services();
    CHECK(all.size() == 5);
    CHECK(all[0].name == "groq" && all[0].model == "whisper-large-v3-turbo");
    CHECK(std::string(all[0].key_hint).find("free key") != std::string::npos);
    Request r;
    Outcome why;
    auto openai = make_transcriber("openai", "k", "gpt-4o-mini-transcribe");
    CHECK(openai->request(tone(100), 16000, r, why) && r.url == "https://api.openai.com/v1/audio/transcriptions");
    auto own = make_transcriber("custom", "", "Systran/faster-whisper-small", "http://192.168.1.20:8000/v1/", "");
    CHECK(own->request(tone(100), 16000, r, why));
    CHECK(r.url == "http://192.168.1.20:8000/v1/audio/transcriptions");
    CHECK(header(r, "Authorization").empty());
    CHECK(r.body.find("name=\"language\"") == std::string::npos);   // no language given: the service guesses
    CHECK(!make_transcriber("custom", "", "m", "")->request(tone(10), 16000, r, why));   // no address
    CHECK(!make_transcriber("groq", "k", "")->request(tone(10), 16000, r, why));          // no model
    CHECK(!make_transcriber("nobody", "k", "m"));
    // A WAV file a player can read: 16-bit mono at the rate given.
    std::string wav = wav_file(tone(3), 16000);
    CHECK(wav.size() == 44 + 6 && wav.compare(0, 4, "RIFF") == 0 && wav.compare(8, 8, "WAVEfmt ") == 0);
    CHECK(static_cast<uint8_t>(wav[24]) == (16000 & 255) && static_cast<uint8_t>(wav[25]) == (16000 >> 8));
}
