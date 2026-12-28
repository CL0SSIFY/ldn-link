// LDN Link overlay (Tesla / Ultrahand, Switch 1 + Switch 2).
//
// Front-end for the ldn-link resident module (Switch 2 kaiHEN plugin / NX1 Atmosphere sysmodule).
// The module holds a laptop-free local-wireless (LDN) network so unmodified LAN games can use it.
//
//   Mode    - \uE0E0 picks Off / Host / Client. Writes sdmc:/ldn-link/role.txt; the module polls it.
//   Max     - \uE0E0 switches between 4 and 8 consoles. Writes sdmc:/ldn-link/max.txt; the host uses it.
//   Status  - this console's state and local-wireless IP, refreshed from sdmc:/ldn-link/status.txt.
//   Peers   - the other consoles on the network, by IP.
//
// One console hosts, the others join as clients. Disconnect from any Wi-Fi network first: the
// radio can only do one at a time. No worker thread needed - the status file is a quick local read.

#define TESLA_INIT_IMPL
#include <ultra.hpp>
#include <tesla.hpp>

#include <sys/stat.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr const char* kDir    = "sdmc:/ldn-link";
constexpr const char* kRole   = "sdmc:/ldn-link/role.txt";
constexpr const char* kMax    = "sdmc:/ldn-link/max.txt";
constexpr const char* kStatus = "sdmc:/ldn-link/status.txt";

struct Status {
    std::string role = "off";
    std::string state = "(module not running)";
    std::string service = "none";
    std::string ip = "-";
    int peers = 0;
    std::vector<std::string> peerIps;
};

// value + text colour flag (true = dimmed/secondary) helper the GUI uses.
void writeRole(const char* r) {
    mkdir(kDir, 0777);
    FILE* f = std::fopen(kRole, "w");
    if (f) { std::fputs(r, f); std::fclose(f); }
}

// How many consoles the host allows: 4 or 8 (default).
int readMax() {
    FILE* f = std::fopen(kMax, "r");
    if (!f) return 8;
    const int c = std::fgetc(f);
    std::fclose(f);
    return c == '4' ? 4 : 8;
}

void writeMax(int n) {
    mkdir(kDir, 0777);
    FILE* f = std::fopen(kMax, "w");
    if (f) { std::fputs(n == 4 ? "4" : "8", f); std::fclose(f); }
}

Status readStatus() {
    Status s;
    FILE* f = std::fopen(kStatus, "r");
    if (!f) return s;                       // module not running / hasn't written yet
    s.state = "idle";
    char line[160];
    while (std::fgets(line, sizeof(line), f)) {
        char* nl = std::strpbrk(line, "\r\n"); if (nl) *nl = 0;
        char* eq = std::strchr(line, '=');
        if (!eq) continue;
        *eq = 0; const char* k = line; const char* v = eq + 1;
        if      (!std::strcmp(k, "role"))    s.role = v;
        else if (!std::strcmp(k, "state"))   s.state = v;
        else if (!std::strcmp(k, "service")) s.service = v;
        else if (!std::strcmp(k, "ip"))      s.ip = v;
        else if (!std::strcmp(k, "peers"))   s.peers = std::atoi(v);
        else if (!std::strncmp(k, "peer", 4)) s.peerIps.push_back(v);
    }
    std::fclose(f);
    return s;
}

const char* roleTick(const std::string& active, const char* r) {
    return active == r ? "\u25CF" : "";      // filled dot on the selected mode
}

class LdnGui : public tsl::Gui {
    tsl::elm::ListItem* m_off = nullptr;
    tsl::elm::ListItem* m_host = nullptr;
    tsl::elm::ListItem* m_client = nullptr;
    tsl::elm::ListItem* m_max = nullptr;
    tsl::elm::ListItem* m_state = nullptr;
    tsl::elm::ListItem* m_svc = nullptr;
    tsl::elm::ListItem* m_ip = nullptr;
    tsl::elm::ListItem* m_peerCount = nullptr;
    std::vector<tsl::elm::ListItem*> m_peerRows;   // fixed slots, filled as peers appear
    Status m_shown;
    u64 m_next = 0;

    void refresh(const Status& s) {
        m_off->setValue(roleTick(s.role, "off"));
        m_host->setValue(roleTick(s.role, "host"));
        m_client->setValue(roleTick(s.role, "client"));
        m_max->setValue(readMax() == 4 ? "up to 4" : "up to 8");
        const bool up = s.state == "hosting" || s.state == "joined";
        m_state->setValue(s.state, !up);
        m_svc->setValue(s.service, s.service == "none");
        m_ip->setValue(s.ip, s.ip == "-" || s.ip == "0.0.0.0");
        char pc[16]; std::snprintf(pc, sizeof(pc), "%d", s.peers);
        m_peerCount->setValue(pc, s.peers == 0);
        for (size_t i = 0; i < m_peerRows.size(); i++) {
            if (i < s.peerIps.size()) { m_peerRows[i]->setText(s.peerIps[i]); m_peerRows[i]->setValue("online"); }
            else { m_peerRows[i]->setText("-"); m_peerRows[i]->setValue(""); }
        }
    }

public:
    tsl::elm::Element* createUI() override {
        auto* frame = new tsl::elm::OverlayFrame("LDN Link", APP_VERSION);
        auto* list = new tsl::elm::List();

        list->addItem(new tsl::elm::CategoryHeader("Mode  \uE0E0 select  (turn other Wi-Fi off first)"));
        m_off = new tsl::elm::ListItem("Off", "");
        m_off->setClickListener([this](u64 k) { if (k & KEY_A) { writeRole("off"); return true; } return false; });
        list->addItem(m_off);
        m_host = new tsl::elm::ListItem("Host  (create the network)", "");
        m_host->setClickListener([this](u64 k) { if (k & KEY_A) { writeRole("host"); return true; } return false; });
        list->addItem(m_host);
        m_client = new tsl::elm::ListItem("Client  (join the network)", "");
        m_client->setClickListener([this](u64 k) { if (k & KEY_A) { writeRole("client"); return true; } return false; });
        list->addItem(m_client);

        list->addItem(new tsl::elm::CategoryHeader("Host setting  \uE0E0 change"));
        m_max = new tsl::elm::ListItem("Max consoles", "");
        m_max->setClickListener([this](u64 k) {
            if (!(k & KEY_A)) return false;
            writeMax(readMax() == 4 ? 8 : 4);
            m_max->setValue(readMax() == 4 ? "up to 4" : "up to 8");
            return true;
        });
        list->addItem(m_max);

        list->addItem(new tsl::elm::CategoryHeader("Status"));
        m_state = new tsl::elm::ListItem("State", "...", true);          list->addItem(m_state);
        m_svc   = new tsl::elm::ListItem("LDN service", "...", true);    list->addItem(m_svc);
        m_ip    = new tsl::elm::ListItem("This console IP", "...", true); list->addItem(m_ip);
        m_peerCount = new tsl::elm::ListItem("Peers connected", "0", true); list->addItem(m_peerCount);

        list->addItem(new tsl::elm::CategoryHeader("Peers  (other consoles)"));
        for (int i = 0; i < 7; i++) {
            auto* row = new tsl::elm::ListItem("-", "", true);
            m_peerRows.push_back(row);
            list->addItem(row);
        }

        frame->setContent(list);
        refresh(readStatus());
        return frame;
    }

    void update() override {
        const u64 now = armTicksToNs(armGetSystemTick());
        if (now < m_next) return;
        m_next = now + 700'000'000ull;       // refresh ~1.4x/sec
        refresh(readStatus());
    }
};

class LdnOverlay : public tsl::Overlay {
public:
    std::unique_ptr<tsl::Gui> loadInitialGui() override { return initially<LdnGui>(); }
};

}  // namespace

int main(int argc, char** argv) {
    return tsl::loop<LdnOverlay>(argc, argv);
}
