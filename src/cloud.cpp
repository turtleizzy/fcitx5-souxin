#include "cloud.h"
#include "settings.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <fcitx-utils/utf8.h>

namespace souxin {
using namespace fcitx;
namespace {
constexpr size_t maxSize = 3 * (192 + 1); // 3 words, two tabs and a newline
// The bridge is a trusted, local client of the user's choosing. No TCP
// fallback, URL, credentials, or external process in the input method.
bool connectLocal(int fd) {
    const char *runtime = std::getenv("XDG_RUNTIME_DIR");
    if (!runtime || runtime[0] != '/') return false;
    struct stat info {};
    if (stat(runtime, &info) || !S_ISDIR(info.st_mode) ||
        info.st_uid != geteuid() || (info.st_mode & 0077)) return false;

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    auto path = std::string(runtime) + "/souxin-sogou.sock";
    if (path.size() >= sizeof(addr.sun_path)) return false;
    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
    if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr))) return false;

    ucred peer{};
    socklen_t length = sizeof(peer);
    return !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) && peer.uid == geteuid();
}

bool isCandidate(const std::string &word) {
    if (!validText(word) || word.size() > 192) return false;
    // Only accept plain Chinese output, never escape sequences or markup.
    for (auto ch : utf8::MakeUTF8CharRange(word)) {
        if (!(ch >= 0x3400 && ch <= 0x9fff) && !(ch >= 0x20000 && ch <= 0x323af) &&
            ch != 0x3007) return false;
    }
    return true;
}

std::vector<std::string> decode(const std::string &line) {
    std::vector<std::string> words;
    for (size_t start = 0; words.size() < 3;) {
        auto stop = line.find('\t', start);
        auto word = line.substr(start, stop - start);
        if (!isCandidate(word) || std::find(words.begin(), words.end(), word) != words.end())
            return {};
        words.push_back(std::move(word));
        if (stop == std::string::npos) return words;
        start = stop + 1;
    }
    return {};
}
} // namespace

void CloudRequest::cancel() {
    debounce_.reset();
    timeout_.reset();
    input_.reset();
    socket_.reset();
    buffer_.clear();
}

void CloudRequest::finish() {
    if (input_) input_->setEnabled(false);
    if (timeout_) timeout_->setEnabled(false);
    socket_.reset();
    buffer_.clear();
}

void CloudRequest::schedule(EventLoop &loop, const std::string &code, Ready valid, Reply deliver) {
    cancel();
    if (code.size() < 6 || code.size() > 64 || !isCode(code)) return;
    debounce_ = loop.addTimeEvent(CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 120000, 5000,
        [this, &loop, code, valid, deliver](auto *, uint64_t) {
            if (valid()) connectBridge(loop, code, deliver);
            return false;
        });
    debounce_->setOneShot();
}

void CloudRequest::connectBridge(EventLoop &loop, const std::string &code, Reply deliver) {
    UnixFD client = UnixFD::own(socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
    if (!client.isValid() || !connectLocal(client.fd())) return;
    std::string request = code + "\n";
    if (send(client.fd(), request.data(), request.size(), MSG_NOSIGNAL) !=
        static_cast<ssize_t>(request.size())) return;
    socket_ = std::move(client);
    timeout_ = loop.addTimeEvent(CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 800000, 5000,
        [this](auto *, uint64_t) { finish(); return false; });
    timeout_->setOneShot();
    input_ = loop.addIOEvent(socket_.fd(), IOEventFlag::In,
        [this, deliver](auto *, int fd, auto) {
            char chunk[256];
            auto count = recv(fd, chunk, sizeof(chunk), 0);
            if (count < 0 && (errno == EAGAIN || errno == EINTR)) return true;
            if (count <= 0 || buffer_.size() + count > maxSize) {
                finish();
                return false;
            }
            buffer_.append(chunk, count);
            auto end = buffer_.find('\n');
            if (end == std::string::npos) return true;
            auto line = buffer_.substr(0, end);
            bool single = end + 1 == buffer_.size();
            finish();
            if (single) {
                auto words = decode(line);
                if (!words.empty()) deliver(std::move(words));
            }
            return false;
        });
}
} // namespace souxin
