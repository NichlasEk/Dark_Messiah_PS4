#include "game_package.h"
#include "mdns.h"
#include "OrbisRecompProvisioner/Provisioner.h"
#include "cracktro_ui.h"
#include "fs_utils.h"
#include "http_server.h"
#include "pad_input.h"
#include "sha256.h"
#include "tracker_audio.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#ifdef __ORBIS__
#include <orbis/SystemService.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>
#include <map>
#include <set>

#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace orbis_provisioner { void LoadDarkMessiahScene(const std::string&); void ToggleDarkMessiahLanguage(); }
using namespace orbis_provisioner;

namespace {

bool ieqPrefix(const std::string& s, const char* prefix) {
    for (size_t i = 0; prefix[i]; ++i) {
        if (i >= s.size()) return false;
        char a = s[i], b = prefix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

bool sendAll(int fd, const void* buf, size_t len) {
    const auto* p = static_cast<const uint8_t*>(buf);
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n <= 0) return false;
        p += n;
        len -= static_cast<size_t>(n);
    }
    return true;
}

void sendText(int fd, int code, const char* status, const char* ctype, const std::string& body) {
    char hdr[512];
    int n = std::snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
        code, status, ctype, body.size());
    if (n > 0) sendAll(fd, hdr, static_cast<size_t>(n));
    if (!body.empty()) sendAll(fd, body.data(), body.size());
}

const char* contentTypeFor(const std::string& name) {
    auto ends = [&](const char* s) {
        size_t n = std::strlen(s);
        return name.size() >= n && name.compare(name.size() - n, n, s) == 0;
    };
    if (ends(".css")) return "text/css; charset=utf-8";
    if (ends(".html")) return "text/html; charset=utf-8";
    if (ends(".js"))   return "application/javascript; charset=utf-8";
    if (ends(".json")) return "application/json; charset=utf-8";
    if (ends(".tsv"))  return "text/plain; charset=utf-8";
    if (ends(".txt"))  return "text/plain; charset=utf-8";
    if (ends(".png"))  return "image/png";
    if (ends(".jpg"))  return "image/jpeg";
    if (ends(".ogg"))  return "audio/ogg";
    if (ends(".wasm")) return "application/wasm";
    if (ends(".gz"))   return "application/octet-stream";
    return "application/octet-stream";
}

bool sendFile(int fd, const std::string& path, const char* ctype) {
    uint64_t sz = 0;
    if (!GetFileSize(path, sz)) return false;
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    const bool is_static_blob = (path.size() >= 3 && (path.compare(path.size() - 3, 3, ".gz") == 0 ||
                                 path.compare(path.size() - 4, 4, ".png") == 0 ||
                                 path.compare(path.size() - 4, 4, ".jpg") == 0 ||
                                 path.compare(path.size() - 4, 4, ".ogg") == 0));
    char hdr[512];
    int hn = std::snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %llu\r\nCache-Control: %s\r\nConnection: close\r\n\r\n",
        ctype, static_cast<unsigned long long>(sz),
        is_static_blob ? "public, max-age=3600" : "no-store");
    bool ok = (hn > 0) && sendAll(fd, hdr, static_cast<size_t>(hn));
    std::vector<uint8_t> buf(65536);
    while (ok) {
        size_t n = fread(buf.data(), 1, buf.size(), f);
        if (n == 0) break;
        ok = sendAll(fd, buf.data(), n);
    }
    fclose(f);
    return ok;
}

std::string urlDecode(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') return c - '0';
                if (c >= 'a' && c <= 'f') return c - 'a' + 10;
                if (c >= 'A' && c <= 'F') return c - 'A' + 10;
                return -1;
            };
            int h = hex(s[i + 1]), l = hex(s[i + 2]);
            if (h >= 0 && l >= 0) {
                out.push_back(static_cast<char>((h << 4) | l));
                i += 2;
                continue;
            }
        }
        out.push_back(s[i] == '+' ? ' ' : s[i]);
    }
    return out;
}

bool safeRelative(const std::string& s) {
    if (s.empty() || s[0] == '/' || s.find("..") != std::string::npos || s.find('\\') != std::string::npos)
        return false;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7F) return false;
    }
    return true;
}

class DarkMessiahServer {
public:
    DarkMessiahServer(std::string assets, std::string work_root, std::string data_root,
                        std::string pkg_dest, uint64_t exp_eboot_size, std::string exp_eboot_sha,
                        SharedProvisionerState& state)
        : assets_(std::move(assets)), work_root_(std::move(work_root)),
          data_root_(std::move(data_root)), pkg_dest_(std::move(pkg_dest)),
          exp_eboot_size_(exp_eboot_size), exp_eboot_sha_(std::move(exp_eboot_sha)),
          state_(state) {
        FILE* input = fopen((assets_ + "/build/allowed.tsv").c_str(), "rb");
        if (!input) return;
        char line[2048], digest[65];
        while (fgets(line, sizeof(line), input)) {
            unsigned long long bytes;
            int pos = 0;
            if (sscanf(line, "%llu %64s %n", &bytes, digest, &pos) != 2 || !pos) { files_.clear(); break; }
            std::string name(line + pos);
            if (!name.empty() && name.back() == '\n') name.pop_back();
            if (!safeRelative(name) || strlen(digest) != 64 || !files_.emplace(name, Entry{bytes, digest}).second) {
                files_.clear();
                break;
            }
        }
        fclose(input);
        state_.verification.required_count = files_.size();
    }

    bool hasManifest() const { return !files_.empty(); }

    bool verify(const std::string& path) {
        const auto entry = files_.find(path);
        if (entry == files_.end()) return false;
        if (verified_.count(path)) return true;
        uint64_t size;
        std::string sha;
        if (!GetFileSize(data_root_ + "/" + path, size) || size != entry->second.size ||
            !Sha256::HashFileHex(data_root_ + "/" + path, sha) || sha != entry->second.sha) return false;
        markVerified(path);
        return true;
    }

    ~DarkMessiahServer() { Stop(); }

    bool Start(uint16_t port) {
        listen_fd_ = socket(AF_INET, SOCK_STREAM, 0);
        if (listen_fd_ < 0) return false;
        int yes = 1;
        setsockopt(listen_fd_, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = INADDR_ANY;
        addr.sin_port = htons(port);
        if (bind(listen_fd_, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) < 0 ||
            listen(listen_fd_, 32) < 0) {
            close(listen_fd_);
            listen_fd_ = -1;
            return false;
        }
        bound_port_ = port;
        running_ = true;
        thread_ = std::thread([this] { runLoop(); });
        return true;
    }

    void Stop() {
        running_ = false;
        if (listen_fd_ >= 0) {
            shutdown(listen_fd_, SHUT_RDWR);
            close(listen_fd_);
            listen_fd_ = -1;
        }
        if (thread_.joinable()) thread_.join();
    }

    uint16_t BoundPort() const { return bound_port_; }

private:
    void markVerified(const std::string& path) {
        verified_.insert(path);
        std::lock_guard<std::mutex> lk(state_.mu);
        state_.verification.verified_count = verified_.size();
    }

    void setStatus(ProvisionerPhase phase, const std::string& msg, double progress, const std::string& err = {}) {
        std::lock_guard<std::mutex> lk(state_.mu);
        state_.phase = phase;
        state_.status_message = msg;
        state_.progress = progress;
        state_.error_message = err;
    }

    void runLoop() {
        while (running_) {
            sockaddr_in cli{};
            socklen_t clen = sizeof(cli);
            int fd = accept(listen_fd_, reinterpret_cast<sockaddr*>(&cli), &clen);
            if (fd < 0) {
                if (!running_) break;
                continue;
            }
            handleClient(fd);
            close(fd);
        }
    }

    bool streamToFile(int fd, const std::string& initial, uint64_t content_len,
                      const std::string& dest, const std::string& label, const std::string& expected) {
        if (!EnsureParentDirectory(dest)) return false;
        const std::string tmp = dest + ".part";
        FILE* f = fopen(tmp.c_str(), "wb");
        if (!f) return false;
        Sha256 sha;
        uint64_t got = 0;
        auto writeChunk = [&](const uint8_t* data, size_t n) -> bool {
            if (fwrite(data, 1, n, f) != n) return false;
            sha.Update(data, n);
            got += n;
            return true;
        };
        bool ok = true;
        if (!initial.empty()) {
            size_t take = std::min<uint64_t>(initial.size(), content_len);
            ok = writeChunk(reinterpret_cast<const uint8_t*>(initial.data()), take);
        }
        std::vector<uint8_t> buf(262144);
        auto t0 = std::chrono::steady_clock::now();
        while (ok && got < content_len) {
            size_t want = std::min<uint64_t>(buf.size(), content_len - got);
            ssize_t n = recv(fd, buf.data(), want, 0);
            if (n <= 0) { ok = false; break; }
            ok = writeChunk(buf.data(), static_cast<size_t>(n));
            auto now = std::chrono::steady_clock::now();
            double secs = std::chrono::duration<double>(now - t0).count();
            {
                std::lock_guard<std::mutex> lk(state_.mu);
                state_.phase = ProvisionerPhase::kReceivingFile;
                state_.current_file = label;
                uint64_t denom = content_len;
                state_.progress = denom ? double(got) / double(denom) : 1.0;
                state_.speed_mbps = secs > 0.1 ? (double(got) / (1024.0 * 1024.0)) / secs : 0.0;
                state_.status_message = "Receiving " + label;
            }
        }
        const bool closed = (fclose(f) == 0);
        if (!ok || !closed || got != content_len) {
            remove(tmp.c_str());
            return false;
        }
        if (sha.FinalHex() != expected || rename(tmp.c_str(), dest.c_str()) != 0) {
            remove(tmp.c_str());
            return false;
        }
        return true;
    }

    void handleClient(int fd) {
        std::string req;
        req.reserve(4096);
        char tmp[2048];
        size_t hdr_end = std::string::npos;
        while (req.size() < 32768) {
            ssize_t n = recv(fd, tmp, sizeof(tmp), 0);
            if (n <= 0) return;
            req.append(tmp, static_cast<size_t>(n));
            hdr_end = req.find("\r\n\r\n");
            if (hdr_end != std::string::npos) break;
        }
        if (hdr_end == std::string::npos) return;

        std::string header = req.substr(0, hdr_end);
        std::string initial = req.substr(hdr_end + 4);
        size_t line_end = header.find("\r\n");
        std::string first_line = (line_end == std::string::npos) ? header : header.substr(0, line_end);
        size_t sp1 = first_line.find(' ');
        size_t sp2 = (sp1 == std::string::npos) ? std::string::npos : first_line.find(' ', sp1 + 1);
        if (sp1 == std::string::npos || sp2 == std::string::npos) return;
        std::string method = first_line.substr(0, sp1);
        std::string full_path = first_line.substr(sp1 + 1, sp2 - sp1 - 1);
        std::string path = full_path;
        std::string query;
        auto qpos = full_path.find('?');
        if (qpos != std::string::npos) {
            path = full_path.substr(0, qpos);
            query = full_path.substr(qpos + 1);
        }

        uint64_t content_len = 0;
        size_t pos = (line_end == std::string::npos) ? header.size() : line_end + 2;
        while (pos < header.size()) {
            size_t next = header.find("\r\n", pos);
            std::string line = header.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
            if (ieqPrefix(line, "Content-Length:")) {
                content_len = std::strtoull(line.c_str() + 15, nullptr, 10);
            }
            if (next == std::string::npos) break;
            pos = next + 2;
        }

        if (method == "GET" && (path == "/" || path == "/index.html")) {
            if (!sendFile(fd, assets_ + "/site.html", "text/html; charset=utf-8"))
                sendText(fd, 404, "Not Found", "text/plain", "Missing site.html");
            return;
        }
        if (method == "GET" && path == "/status") {
            std::lock_guard<std::mutex> lk(state_.mu);
            char js[128];
            std::snprintf(js, sizeof(js), "{\"phase\":%u,\"progress\":%.4f,\"done\":%s}",
                static_cast<unsigned>(state_.phase), state_.progress,
                state_.provisioning_done ? "true" : "false");
            sendText(fd, 200, "OK", "application/json", js);
            return;
        }
        if (method == "POST" && path == "/progress") {
            unsigned step=0,done=0,total=0;
            if (content_len || std::sscanf(query.c_str(), "step=%u&done=%u&total=%u", &step,&done,&total)!=3 || step>5 || done>total) {
                sendText(fd,400,"Bad Request","text/plain","Invalid progress");
                return;
            }
            const char* labels[]={"Kontrollerar spelmappen","Översätter spelkoden","Kompilerar spelkoden","Länkar körfilen","Bygger PS4-shaders","Överför spelfiler"};
            char msg[160];
            if(total) std::snprintf(msg,sizeof(msg),"%s · %u / %u",labels[step],done,total);
            else std::snprintf(msg,sizeof(msg),"%s",labels[step]);
            setStatus(ProvisionerPhase::kExtracting,msg,total?double(done)/total:0.);
            sendText(fd,200,"OK","application/json","{\"ok\":true}");
            return;
        }
        if (method == "GET" && path.rfind("/build/", 0) == 0) {
            std::string rel = path.substr(7);
            if (rel == "art.png") {
                if (!sendFile(fd, assets_ + "/art.png", "image/png"))
                    sendText(fd, 404, "Not Found", "text/plain", "Missing art");
                return;
            }
            if (rel == "bg.jpg") {
                if (!sendFile(fd, assets_ + "/bg.jpg", "image/jpeg"))
                    sendText(fd, 404, "Not Found", "text/plain", "Missing bg");
                return;
            }
            if (rel == "music.ogg") {
                if (!sendFile(fd, assets_ + "/music.ogg", "audio/ogg"))
                    sendText(fd, 404, "Not Found", "text/plain", "Missing music");
                return;
            }
            if (!safeRelative(rel) || !sendFile(fd, assets_ + "/build/" + rel, contentTypeFor(rel)))
                sendText(fd, 404, "Not Found", "text/plain", "Not found");
            return;
        }
        if ((method == "GET" && path == "/has") || (method == "POST" && path == "/upload/file")) {
            auto end = query.find('&');
            std::string rel = query.rfind("path=", 0) == 0 ? urlDecode(query.substr(5, end == std::string::npos ? end : end - 5)) : "";
            auto found = files_.find(rel);
            if (found == files_.end()) {
                sendText(fd, 400, "Bad Request", "text/plain", "Unknown disc file");
                return;
            }
            if (method == "GET") {
                sendText(fd, 200, "OK", "application/json", verify(rel) ? "{\"has\":true}" : "{\"has\":false}");
                return;
            }
            if (content_len != found->second.size ||
                !streamToFile(fd, initial, content_len, data_root_ + "/" + rel, rel, found->second.sha)) {
                sendText(fd, 400, "Bad Request", "text/plain", "Invalid game file");
                return;
            }
            markVerified(rel);
            sendText(fd, 200, "OK", "application/json", "{\"ok\":true}");
            return;
        }
        if (method == "POST" && path == "/upload/eboot.bin") {
            if (verified_.size() != files_.size()) {
                sendText(fd, 409, "Conflict", "text/plain", "Game files incomplete");
                return;
            }
            const std::string eboot_dest = work_root_ + "/eboot.bin";
            if (content_len != exp_eboot_size_ ||
                !streamToFile(fd, initial, content_len, eboot_dest, "eboot.bin", exp_eboot_sha_)) {
                remove(eboot_dest.c_str());
                setStatus(ProvisionerPhase::kError, "eboot.bin checksum mismatch", 0, "Invalid eboot.bin");
                sendText(fd, 400, "Bad Request", "text/plain", "Invalid eboot.bin checksum");
                return;
            }
            setStatus(ProvisionerPhase::kBuildingFpkg, "Assembling DarkMessiah-EutherPort-0.01.pkg", 0.0);
            std::unique_ptr<FILE, decltype(&fclose)> rf(fopen((assets_ + "/game.recipe").c_str(), "rb"), fclose);
            darkmessiah_ep::Recipe recipe;
            bool ok = rf && recipe.read(rf.get()) &&
                      recipe.assemble(rf.get(), eboot_dest, pkg_dest_, [&](double p) {
                          std::lock_guard<std::mutex> lk(state_.mu);
                          state_.progress = p;
                      });
            remove(eboot_dest.c_str());
            if (!ok) {
                setStatus(ProvisionerPhase::kError, "Package assembly failed", 0, "Check free disk space");
                sendText(fd, 500, "Internal Server Error", "text/plain", "Package assembly failed");
                return;
            }
            {
                std::lock_guard<std::mutex> lk(state_.mu);
                state_.phase = ProvisionerPhase::kComplete;
                state_.status_message = "Game package ready in /data/pkg";
                state_.progress = 1.0;
                state_.error_message.clear();
                state_.provisioning_done = true;
            }
            sendText(fd, 200, "OK", "application/json", "{\"ok\":true,\"ready\":true}");
            return;
        }
        sendText(fd, 404, "Not Found", "text/plain", "Not found");
    }

    struct Entry { uint64_t size; std::string sha; };
    std::map<std::string, Entry> files_;
    std::set<std::string> verified_;
    std::string assets_, work_root_, data_root_, pkg_dest_;
    uint64_t exp_eboot_size_ = 0;
    std::string exp_eboot_sha_;
    SharedProvisionerState& state_;
    int listen_fd_ = -1;
    uint16_t bound_port_ = 0;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

} // namespace

int main(int argc, char** argv) {
    std::string assets = "/app0";
    std::string work_root = "/data/recomp/EutherPort/EPRT00005";
    std::string data_root = "/data/darkmessiah";
    std::string pkg_dest = "/data/pkg/DarkMessiah-EutherPort-0.01.pkg";
    uint16_t preferred_port = 80;
#ifndef __ORBIS__
    if (argc != 6) {
        fprintf(stderr, "darkmessiah_installer ASSETS WORK_ROOT DATA_ROOT OUTPUT_PKG PORT\n");
        return 2;
    }
    assets = argv[1];
    work_root = argv[2];
    data_root = argv[3];
    pkg_dest = argv[4];
    preferred_port = static_cast<uint16_t>(std::stoi(argv[5]));
#endif

    uint64_t exp_eboot_size = 0;
    char exp_eboot_sha_buf[128]{};
    if (FILE* ef = fopen((assets + "/build/executable.tsv").c_str(), "rb")) {
        if (fscanf(ef, "%llu %127s", reinterpret_cast<unsigned long long*>(&exp_eboot_size), exp_eboot_sha_buf) != 2)
            exp_eboot_size = 0;
        fclose(ef);
    }
    if (!exp_eboot_size || std::strlen(exp_eboot_sha_buf) != 64) {
        fprintf(stderr, "Missing or invalid executable.tsv\n");
        return 1;
    }

    std::unique_ptr<FILE, decltype(&fclose)> rf(fopen((assets + "/game.recipe").c_str(), "rb"), fclose);
    darkmessiah_ep::Recipe recipe;
    if (!rf || !recipe.read(rf.get())) {
        fprintf(stderr, "Missing or invalid game.recipe\n");
        return 1;
    }

    GameManifest manifest{};
    manifest.title = "EutherPort · Dark Messiah PS4";
    manifest.presenter = "EutherPort";
    manifest.title_id = "EPRT00005";
    manifest.ready_title = "Dark Messiah";
    manifest.ready_package = "DarkMessiah-EutherPort-0.01.pkg";
    manifest.single_file_upload = true;
    manifest.data_root = work_root;

    SharedProvisionerState state;
    DarkMessiahServer server(assets, work_root, data_root, pkg_dest,
                               exp_eboot_size, exp_eboot_sha_buf, state);
    LocalName mdns;

    if (!server.hasManifest()) return 1;
    {
        if (!EnsureDirectoryExists(work_root) || !EnsureDirectoryExists(data_root) || !EnsureParentDirectory(pkg_dest))
            return 1;
        state.local_ip = DetectLocalIpv4Address();
        if (!server.Start(preferred_port)) {
            if (!server.Start(8080)) return 1;
        }
        const uint16_t port = server.BoundPort();
        const std::string suffix = (port == 80) ? std::string{} : ":" + std::to_string(port);
        // Host validation must not answer the real console's mDNS name on the LAN.
        bool advertise_name = false;
#ifdef __ORBIS__
        advertise_name = mdns.start(state.local_ip);
#endif
        state.url = "http://" + (advertise_name ? std::string("eutherport.local") : state.local_ip) + suffix;
        manifest.display_hint = "Go to " + state.url + " in Firefox/Chrome   *   LAN: http://" + state.local_ip + suffix + "   *   Triangle: Mute Music   *   ";
        printf("EutherPort Dark Messiah listening on %s (%s)\n", state.url.c_str(), state.local_ip.c_str());
        fflush(stdout);
    }

    CracktroUi ui;
    TrackerAudio audio;
    PadInput pad;
    if (!ui.Init(state.url)) return 1;
#ifdef __ORBIS__
    sceSystemServiceHideSplashScreen();
#endif
    LoadDarkMessiahScene(assets + "/scene.bgra");
    pad.Init();
    if (!state.provisioning_done) audio.Start(nullptr, 0, assets + "/blade-and-mana.mod");

    for (;;) {
        mdns.poll();
        auto actions = pad.Poll();
        // Options is unused for verification in this installer; use its press edge for language.
        if (actions.trigger_verify) ToggleDarkMessiahLanguage();
        if (actions.toggle_mute) {
            bool mute = !state.audio_muted.load();
            state.audio_muted = mute;
            audio.SetMuted(mute);
        }
        ui.RenderFrame(manifest, state);
        if (state.provisioning_done) {
            server.Stop();

#ifndef __ORBIS__
            return 0;
#endif
        }
        timespec delay{0, 16000000};
        nanosleep(&delay, nullptr);
    }
}
