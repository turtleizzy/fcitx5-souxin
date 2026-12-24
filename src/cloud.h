#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <fcitx-utils/event.h>
#include <fcitx-utils/unixfd.h>

namespace souxin {

// One pending request per input context. All events run on the Fcitx loop.
class CloudRequest {
public:
    using Ready = std::function<bool()>;
    using Reply = std::function<void(std::vector<std::string>)>;
    void schedule(fcitx::EventLoop &loop, const std::string &code, Ready valid, Reply deliver);
    void cancel();

private:
    void connectBridge(fcitx::EventLoop &loop, const std::string &code, Reply deliver);
    void finish();
    std::string buffer_;
    fcitx::UnixFD socket_;
    std::unique_ptr<fcitx::EventSourceTime> debounce_, timeout_;
    std::unique_ptr<fcitx::EventSourceIO> input_;
};

} // namespace souxin
