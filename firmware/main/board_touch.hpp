// The board's touch screen (its GT911, through the board's package) as Standard's button, which this board does not
// have: a touch anywhere is the button going down, and taking the finger off is it being let go, after however long
// it was held (core: Device::button_down and button_up). Where on the character a touch lands (Standard's touch
// edition) comes later.
#pragma once

#include <functional>
#include <string>

namespace lite::firmware {

// Starts reading the touch screen on a task of its own; false, with why.
bool start_touch(std::function<void()> down, std::function<void(double held)> up, std::string& why);

}  // namespace lite::firmware
