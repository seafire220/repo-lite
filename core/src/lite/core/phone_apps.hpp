// Face tracking from an app on the owner's phone, for "Copy me" (live_motion.*): the main project's
// core/companion/phone_apps.py, ported, and checked against it (tools/record_standard/record_live.py).
//
// Two protocols, both over the home network's UDP, both made for apps on a computer to receive a phone's face
// tracking (the phone does the tracking; the device only listens):
// - VTube Studio's, which MeowFace (Android) also speaks. The device asks the phone for data by sending
//   {"messageType": "iOSTrackingDataRequest", "time": seconds, "sentBy": name, "ports": [port]} to the phone's UDP
//   port 21412, again before `time` runs out; the phone sends JSON to that port: whether a face is found, the head's
//   rotation (degrees), and the 52 ARKit blendshapes as [{"k": name, "v": 0..1}].
// - iFacialMocap's (iPhone). The device sends a fixed string to the phone's UDP port 49983; the phone sends text to
//   the device's port 49983, 60 times a second: "name&value|...|=head#x,y,z,px,py,pz|..." with the blendshapes 0 to
//   100 and the head's Euler angles in degrees.
// Each frame becomes the stage's controls: the face from the blendshapes (as a video's), the head's turn, nod and
// tilt from its angles, which follow Apple's ARKit (the settings page can mirror them and flip up and down).
#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "lite/core/mocap.hpp"

namespace lite::core::phone_apps {

constexpr int kVtsPort = 21412;
constexpr int kIfmPort = 49983;
constexpr const char* kIfmHello = "iFacialMocap_sahuasouryya9218sauhuiayeta91555dy3719|sendDataVersion=v2";
constexpr const char* kAppName = "Character device";
constexpr double kAskEvery = 0.5;     // seconds between VTube Studio requests
constexpr double kAskFor = 2.0;       // seconds each request asks for
constexpr double kHelloEvery = 3.0;   // seconds between iFacialMocap start strings (again, in case the app restarted)
constexpr size_t kMaxPacket = 16 * 1024;

// The apps by their setting's name: "vts" VTube Studio or MeowFace, "ifm" iFacialMocap; "" for another.
std::string app_label(std::string_view app);

// The phone's address, checked: an IP address on the home network (private, link-local or loopback, as Python's
// ipaddress says), written as Python writes it; false, with why in Standard's words.
bool phone_address(std::string_view text, std::string& out, std::string& why);

// One frame from an app: whether a face was found, its blendshapes by ARKit's names (0 to 1), the head's angles.
struct Frame {
    bool face = false;
    std::map<std::string, double> blend;
    double pitch = 0, yaw = 0, roll = 0;
};
std::optional<Frame> parse_vts(std::string_view data);
std::optional<Frame> parse_ifm(std::string_view data);
// An app's frame as the stage's controls (not yet measured from rest): none when no face was found.
mocap::Controls app_controls(const std::optional<Frame>& frame);

// Face tracking from an app on the phone at `address`, handed to `on_frame` on the link's own thread.
class AppLink {
public:
    // Starts listening (and asking): none, with why, when the address or app is wrong or the device cannot listen.
    // `local_port`: -1 for the app's own (any free port for VTube Studio, 49983 for iFacialMocap); `phone_port`: -1
    // for the app's.
    static std::unique_ptr<AppLink> start(const std::string& app, std::string_view address,
                                          std::function<void(const mocap::Controls&)> on_frame, std::string& why,
                                          int local_port = -1, int phone_port = -1);
    ~AppLink();
    AppLink(const AppLink&) = delete;
    AppLink& operator=(const AppLink&) = delete;

    const std::string& app() const { return app_; }
    const std::string& address() const { return address_; }
    int port() const { return port_; }
    size_t frames() const { return frames_; }
    std::string error();

private:
    AppLink() = default;
    void run();
    void send_to_phone(std::string_view data);

    std::string app_, address_;
    int phone_port_ = 0, port_ = 0, fd_ = -1;
    bool v6_ = false;
    std::function<void(const mocap::Controls&)> on_frame_;
    std::atomic<size_t> frames_{0};
    std::atomic<bool> quit_{false};
    std::mutex error_mutex_;
    std::string error_;
    std::thread thread_;
};

}  // namespace lite::core::phone_apps
