#include "meter.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <poll.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <string>
#include <vector>

namespace {
// The socket carries one complete native snapshot between processes from the same APK.
static_assert(sizeof(Reading) == 16 * sizeof(double) + 2 * sizeof(uint32_t), "Meter packet has padding");

double dsp_load(int fd, unsigned long query) {
    uint32_t percent = 0;
    return fd >= 0 && ioctl(fd, query, &percent) == 0 && percent <= 100 ? double(percent) : NAN;
}

std::string line(const std::string& path, const char* prefix = "") {
    FILE* f = path.empty() ? nullptr : std::fopen(path.c_str(), "r");
    if (!f) return {};
    char buf[256];
    std::string result;
    while (std::fgets(buf, sizeof(buf), f)) {
        size_t count = std::strcspn(buf, "\r\n");
        result.append(buf, count);
        if (!buf[count] && !std::feof(f)) continue;
        if (result.compare(0, std::strlen(prefix), prefix) == 0) break;
        result.clear();
    }
    std::fclose(f);
    return result.compare(0, std::strlen(prefix), prefix) == 0 ? result : "";
}

double number(const std::string& path) {
    std::string s = line(path);
    char* end;
    double n = std::strtod(s.c_str(), &end);
    return end == s.c_str() || !std::isfinite(n) ? NAN : n;
}

std::vector<std::string> entries(const std::string& dir, const char* prefix) {
    std::vector<std::string> paths;
    DIR* d = opendir(dir.c_str());
    if (d) {
        while (dirent* e = readdir(d)) {
            if (!std::strncmp(e->d_name, prefix, std::strlen(prefix))) paths.push_back(dir + "/" + e->d_name);
        }
        closedir(d);
    }
    return paths;
}

double temp_c(double milli) {
    const double c = milli / 1000.0;
    return c >= -40 && c <= 150 ? c : NAN;
}

double hottest(const std::vector<std::string>& zones) {
    double peak = NAN;
    for (const auto& p : zones) peak = std::fmax(peak, temp_c(number(p)));
    return peak;
}

bool numbered(const std::string& name, const char* stem) {
    const size_t n = std::strlen(stem);
    return name.compare(0, n, stem) == 0 && name.size() > n &&
            name.find_first_not_of("0123456789", n) == std::string::npos;
}

struct Sources {
    std::vector<std::string> cpu, gpu, reg, ddr;
    std::string cpu_w, gpu_w;
    bool pmic = false;
    Sources() {
        std::vector<std::string> chips;
        for (const auto& p : entries("/sys/class/thermal", "thermal_zone")) {
            std::string n = line(p + "/type");
            if (n.compare(0, 4, "cpu-") == 0 && n.size() > 4 && std::isdigit(n[4])) {
                cpu.push_back(p + "/temp");
            } else if (n == "cpu-thermal" || n == "cpu_thermal" || numbered(n, "cpu_little") ||
                    numbered(n, "cpu_big") || numbered(n, "cpu_bigbig")) {
                cpu.push_back(p + "/temp");
            }
            if (numbered(n, "gpu") || n == "gpu-thermal" || n == "gpu_thermal") gpu.push_back(p + "/temp");
            if (n == "ddr" || n == "ddr-thermal" || n == "ddr_thermal" || numbered(n, "dram_ch"))
                ddr.push_back(p + "/temp");
            if (n.find("vrm") != std::string::npos) {
                reg.push_back(p + "/temp");
            } else if (n.compare(0, 8, "pm8550ve") == 0 || numbered(n.substr(0, n.find('_')), "pmic")) {
                chips.push_back(p + "/temp");
            }
        }
        if (reg.empty() && !chips.empty()) {
            reg.swap(chips);
            pmic = true;
        }
        for (const auto& d : entries("/sys/class/hwmon", "hwmon")) {
            for (const auto& p : entries(d, "power")) {
                if (p.size() < 6 || p.compare(p.size() - 6, 6, "_label") != 0) continue;
                std::string n = line(p);
                for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (n == "cpu" || n == "vdd_cpu") cpu_w = p.substr(0, p.size() - 6) + "_input";
                if (n == "gpu" || n == "vdd_gpu") gpu_w = p.substr(0, p.size() - 6) + "_input";
            }
        }
    }
};

struct Mtk {
    std::string mali_clk;
    const long page = sysconf(_SC_PAGESIZE);
    const bool ged = access("/sys/kernel/ged/hal", F_OK) == 0;
    const bool proc = access("/proc/mtk_mali", F_OK) == 0;
    const bool opp = access("/proc/gpufreqv2/gpufreq_status", R_OK) == 0;
    const bool therm = access("/sys/kernel/thermal/cpu_temp", R_OK) == 0;
    const bool gpu_info = access("/sys/kernel/thermal/gpu_info", R_OK) == 0;
    const bool dram = access("/sys/bus/platform/drivers/dramc_drv/dram_data_rate", R_OK) == 0;
    const bool dvfsrc = access("/sys/kernel/helio-dvfsrc/dvfsrc_dump", R_OK) == 0;
    std::vector<std::string> gpu_mem;

    Mtk() {
        for (const auto& p : entries("/sys/class/devfreq", "")) {
            auto pos = p.find_last_of("/.");
            if (p.substr(pos + 1) == "mali" && access((p + "/cur_freq").c_str(), R_OK) == 0) {
                mali_clk = p + "/cur_freq";
                break;
            }
        }
        for (const auto* p : {"/proc/mtk_mali/gpu_memory", "/sys/kernel/debug/mali0/gpu_memory",
                              "/d/mali0/gpu_memory"})
            if (access(p, R_OK) == 0) gpu_mem.emplace_back(p);
    }

    double clock() const {
        double freq;
        int idx;
        char tail;
        // GED writes the OPP index before the frequency in kHz.
        if (ged && std::sscanf(line("/sys/kernel/ged/hal/current_freqency").c_str(),
                "%d %lf %c", &idx, &freq, &tail) == 2 && idx >= 0 && freq > 0 && std::isfinite(freq))
            return freq / 1000.0;
        freq = number(mali_clk);
        if (freq > 0) return freq / 1e6;
        if (opp && std::sscanf(line("/proc/gpufreqv2/gpufreq_status", "[GPU-OPP]").c_str(),
                "[GPU-OPP] Index: %d, Freq: %lf", &idx, &freq) == 2 && idx >= 0 && freq > 0 && std::isfinite(freq))
            return freq / 1000.0;
        return NAN;
    }

    double load() const {
        int active, block, idle;
        char tail;
        if (ged && std::sscanf(line("/sys/kernel/ged/hal/gpu_utilization").c_str(), "%d %d %d %c",
                &active, &block, &idle, &tail) == 3 && active >= 0 && active <= 100)
            return active;
        if (proc && std::sscanf(line("/proc/mtk_mali/utilization").c_str(), "ACTIVE=%d", &active) == 1 &&
                active >= 0 && active <= 100) return active;
        return NAN;
    }

    double used_mib() const {
        if (page <= 0) return NAN;
        for (const auto& path : gpu_mem) {
            char name[32], tail;
            long long pages;
            // The device total includes the per-context rows that follow it.
            if (std::sscanf(line(path, "mali").c_str(), "%31s %lld %c", name, &pages, &tail) == 2 &&
                    numbered(name, "mali") && pages >= 0) return double(pages) * page / 1048576.0;
        }
        return NAN;
    }

    double cpu_temp() const {
        std::string row = line("/sys/kernel/thermal/cpu_temp");
        double peak = NAN;
        const char* p = row.c_str();
        for (;;) {
            char* end;
            double milli = std::strtod(p, &end);
            if (end == p || (*end && *end != ',')) return NAN;
            peak = std::fmax(peak, temp_c(milli));
            if (!*end) return peak;
            p = end + 1;
        }
    }

    double ram_rate() const {
        double rate;
        char tail;
        if (dram && std::sscanf(line("/sys/bus/platform/drivers/dramc_drv/dram_data_rate").c_str(),
                "DRAM data rate = %lf %c", &rate, &tail) == 1 && rate > 0 && std::isfinite(rate)) return rate;
        if (dvfsrc) {
            std::string row = line("/sys/kernel/helio-dvfsrc/dvfsrc_dump", "DDR");
            int end = 0;
            if (std::sscanf(row.c_str(), "DDR : %lf khz %n", &rate, &end) == 1 && end &&
                    !row[end] && rate > 0 && std::isfinite(rate)) return rate / 1000.0;
        }
        return NAN;
    }

    void read(Reading& v) const {
        if (!std::isfinite(v.gpu_mhz)) v.gpu_mhz = clock();
        if (!std::isfinite(v.gpu_load)) v.gpu_load = load();
        if (!std::isfinite(v.gpu_mb)) v.gpu_mb = used_mib();
        if (!std::isfinite(v.cpu_c) && therm) v.cpu_c = cpu_temp();
        if (!std::isfinite(v.gpu_c) && gpu_info) {
            int milli, limit, freq;
            if (std::sscanf(line("/sys/kernel/thermal/gpu_info").c_str(), "%d,%d,%d",
                    &milli, &limit, &freq) == 3) v.gpu_c = temp_c(milli);
        }
        if (!std::isfinite(v.ddr_mhz)) v.ddr_mts = ram_rate();
    }
};

struct Battery {
    enum Pack { reported, series, separate };
    const std::string vendor = "/sys/class/oplus_chg/battery/battery_log_";
    const std::string header = line(vendor + "head");
    std::string supply;

    Battery() {
        const std::string dir = "/sys/class/power_supply";
        if (line(dir + "/battery/type") == "Battery") {
            supply = dir + "/battery";
        } else {
            for (const auto& p : entries(dir, "")) {
                if (line(p + "/type") == "Battery") {
                    supply = p;
                    break;
                }
            }
        }
    }

    static int cell_num(const std::string& path) {
        unsigned char word[4];
        FILE* f = std::fopen(path.c_str(), "rb");
        if (!f) return 0;
        bool valid = std::fread(word, 1, sizeof(word), f) == sizeof(word) &&
                word[0] == 0 && word[1] == 0 && word[2] == 0;
        std::fclose(f);
        return valid && (word[3] == 1 || word[3] == 2) ? word[3] : 0;
    }

    static Pack topology() {
        const std::string node = "/sys/class/oplus_mms/gauge/device/of_node/";
        // With two series gauges, OPlus reports the main cell voltage in the battery supply. The gauge log holds
        // the sub cell voltage and the mean current.
        if (cell_num(node + "oplus,gauge_ic_connect") == 1) return separate;
        const char* prop = "/of_node/oplus,batt_num";
        int cells = cell_num(node + "oplus,batt_num");
        if (cells) return cells == 2 ? series : reported;
        for (const auto& p : entries("/sys/bus/i2c/devices", "")) {
            int n = cell_num(p + prop);
            if (n && cells && n != cells) return reported;
            if (n) cells = n;
        }
        return cells == 2 ? series : reported;
    }

    const Pack pack = header.empty() ? reported : topology();

    static bool gauge(const std::string& head, const std::string& row, Pack pack, double sys_mv, Reading& v) {
        const char* key = head.c_str();
        const char* field = row.c_str();
        double high = NAN, low = NAN, ma = NAN;
        for (;;) {
            const size_t n = std::strcspn(key, ","), len = std::strcspn(field, ",");
            double* out = nullptr;
            if (n == 7 && !std::strncmp(key, "vbat_mv", n)) out = &high;
            if (n == 11 && !std::strncmp(key, "vbat_min_mv", n)) out = &low;
            if (n == 7 && !std::strncmp(key, "ibat_ma", n)) out = &ma;
            if (out) {
                char* end;
                double value = std::strtod(field, &end);
                if (end != field && end == field + len && std::isfinite(value)) *out = value;
            }
            if (!key[n] || !field[len]) break;
            key += n + 1;
            field += len + 1;
        }
        if (!(high > 0.0) || !std::isfinite(ma)) return false;
        double mv = high;
        // Some gauges report the series pack voltage, others the highest and lowest cell voltages.
        if (sys_mv >= 6000.0) {
            mv = sys_mv;
        } else if (pack != reported && high < 6000.0) {
            const double first = pack == separate ? sys_mv : high;
            if (!(first > 0.0) || !(low > 0.0 && low < 6000.0)) return false;
            mv = first + low;
        }
        v.bat_w = mv * std::abs(ma) / 1e6;
        v.flow = ma < 0.0 ? Flow::charge : (ma > 0.0 ? Flow::draw : Flow::idle);
        return true;
    }

    void read(Reading& v) const {
        double uw = supply.empty() ? NAN : number(supply + "/power_now");
        if (std::isfinite(uw) && uw != 0.0) {
            v.bat_w = std::abs(uw) / 1e6;
        } else {
            double uv = supply.empty() ? NAN : number(supply + "/voltage_now");
            // OPlus power supplies report mV on MediaTek and µV on Qualcomm devices.
            double sys_mv = uv > 100000.0 ? uv / 1000.0 : uv;
            if (!header.empty() && gauge(header, line(vendor + "content"), pack, sys_mv, v)) return;
            if (supply.empty() || line(supply + "/model_name") == "oplus battery") return;
            double ua = number(supply + "/current_now");
            if (!(uv > 0.0) || !std::isfinite(ua)) return;
            v.bat_w = uv * std::abs(ua) / 1e12;
        }
        const std::string status = line(supply + "/status");
        if (v.bat_w == 0.0) {
            v.flow = Flow::idle;
        } else if (status == "Charging") {
            v.flow = Flow::charge;
        } else if (status == "Discharging") {
            v.flow = Flow::draw;
        }
    }
};

void memory(Reading& v) {
    FILE* f = std::fopen("/proc/meminfo", "r");
    if (!f) return;
    char buf[160], key[48];
    double val, total = NAN, avail = NAN;
    while (std::fgets(buf, sizeof(buf), f)) {
        if (std::sscanf(buf, "%47[^:]: %lf", key, &val) != 2) continue;
        if (!std::strcmp(key, "MemTotal")) {
            total = val;
        } else if (!std::strcmp(key, "MemAvailable")) {
            avail = val;
        } else if (!std::strcmp(key, "GPUTotalUsed")) {
            v.gpu_mb = val / 1024.0;
        }
    }
    std::fclose(f);
    v.ram_mb = (total - avail) / 1024.0;
    if (!std::isfinite(v.gpu_mb)) v.gpu_mb = number("/sys/class/kgsl/kgsl/page_alloc") / 1048576.0;
}

struct CpuLoad {
    unsigned long long prev = 0, idle = 0;
    double next() {
        unsigned long long s[8] = {};
        if (std::sscanf(line("/proc/stat").c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                s, s + 1, s + 2, s + 3, s + 4, s + 5, s + 6, s + 7) < 4) return NAN;
        unsigned long long sum = 0, rest = s[3] + s[4];
        for (auto n : s) sum += n;
        double pct = prev && sum > prev && rest >= idle ?
                100.0 * (1.0 - double(rest - idle) / double(sum - prev)) : NAN;
        prev = sum;
        idle = rest;
        return pct;
    }
};

struct Sampler {
    Sources src;
    Mtk mtk;
    Battery battery;
    CpuLoad cpu;
    const std::string gpu = "/sys/class/kgsl/kgsl-3d0/";
    int dsp = open("/dev/sysmon_subsystem_stats", O_RDONLY | O_CLOEXEC);
    ~Sampler() { if (dsp >= 0) close(dsp); }

    Reading sample() {
        Reading v;
        v.gpu_c = temp_c(number(gpu + "temp"));
        v.gpu_load = number(gpu + "gpu_busy_percentage");
        v.gpu_mhz = number(gpu + "gpuclk") / 1e6;
        // Qualcomm sysmon reports separate, device-wide matrix and vector engine loads.
        v.hmx = dsp_load(dsp, _IOR('q', 2, uint32_t));
        v.hvx = dsp_load(dsp, _IOR('q', 1, uint32_t));
        if (!std::isfinite(v.gpu_c)) v.gpu_c = temp_c(number("/sys/kernel/gpu/gpu_tmu"));
        if (!std::isfinite(v.gpu_c)) v.gpu_c = hottest(src.gpu);
        if (!std::isfinite(v.gpu_load)) v.gpu_load = number("/sys/kernel/gpu/gpu_busy");
        if (!std::isfinite(v.gpu_mhz)) v.gpu_mhz = number("/sys/kernel/gpu/gpu_clock");
        v.ddr_mhz = number("/sys/devices/system/cpu/bus_dcvs/DDR/cur_freq") / 1000.0;
        v.cpu_c = hottest(src.cpu);
        v.reg_c = hottest(src.reg);
        v.pmic = src.pmic;
        v.ddr_c = hottest(src.ddr);
        v.cpu_w = number(src.cpu_w) / 1e6;
        v.gpu_w = number(src.gpu_w) / 1e6;
        v.cpu_load = cpu.next();
        memory(v);
        mtk.read(v);
        battery.read(v);
        return v;
    }
};

bool request(int fd, bool& pending, Reading& v) {
    if (!pending) pending = send(fd, "?", 1, MSG_DONTWAIT | MSG_NOSIGNAL) == 1;
    if (!pending) return false;
    pollfd item{fd, POLLIN, 0};
    if (::poll(&item, 1, 100) <= 0) return false;
    pending = false;
    return recv(fd, &v, sizeof(v), MSG_DONTWAIT | MSG_TRUNC) == sizeof(v);
}
}

Meter::Meter(int fd) : peer(fd), worker(&Meter::poll, this) {}
Meter::~Meter() {
    {
        std::lock_guard<std::mutex> guard(lock);
        stop = true;
    }
    wake.notify_one();
    worker.join();
}

Reading Meter::read() {
    std::lock_guard<std::mutex> guard(lock);
    return last;
}

void Meter::poll() {
    std::unique_ptr<Sampler> local;
    bool pending = false;
    for (;;) {
        Reading v;
        if (peer < 0 || !request(peer, pending, v)) {
            if (!local) local.reset(new Sampler);
            v = local->sample();
        }
        std::unique_lock<std::mutex> guard(lock);
        last = v;
        if (wake.wait_for(guard, std::chrono::seconds(1), [this] { return stop; })) break;
    }
}

void Meter::serve(int fd) {
    std::unique_ptr<Sampler> src;
    char cmd;
    while (TEMP_FAILURE_RETRY(recv(fd, &cmd, 1, 0)) == 1 && cmd == '?') {
        if (!src) src.reset(new Sampler);
        const Reading v = src->sample();
        if (TEMP_FAILURE_RETRY(send(fd, &v, sizeof(v), MSG_NOSIGNAL)) != sizeof(v)) break;
    }
}
