#include "meter.h"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <string>
#include <vector>

namespace {
double dsp_load(int fd, unsigned long query) {
    uint32_t percent = 0;
    return fd >= 0 && ioctl(fd, query, &percent) == 0 && percent <= 100 ? double(percent) : NAN;
}

std::string line(const std::string& path) {
    FILE* f = path.empty() ? nullptr : std::fopen(path.c_str(), "r");
    if (!f) return {};
    char buf[256];
    std::string result;
    while (std::fgets(buf, sizeof(buf), f)) {
        size_t count = std::strcspn(buf, "\r\n");
        result.append(buf, count);
        if (buf[count]) break;
    }
    std::fclose(f);
    return result;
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

double hottest(const std::vector<std::string>& zones) {
    double peak = NAN;
    for (const auto& p : zones) {
        double c = number(p) / 1000.;
        if (c >= -40 && c <= 150) peak = std::fmax(peak, c);
    }
    return peak;
}

struct Sources {
    std::vector<std::string> cpu, reg, ddr;
    std::string cpu_w, gpu_w;
    bool pmic = false;
    Sources() {
        std::vector<std::string> chips;
        for (const auto& p : entries("/sys/class/thermal", "thermal_zone")) {
            std::string n = line(p + "/type");
            if (n.compare(0, 4, "cpu-") == 0 && n.size() > 4 && std::isdigit(n[4])) cpu.push_back(p + "/temp");
            else if (n == "cpu-thermal" || n == "cpu_thermal") cpu.push_back(p + "/temp");
            if (n == "ddr" || n == "ddr-thermal" || n == "ddr_thermal") ddr.push_back(p + "/temp");
            if (n.find("vrm") != std::string::npos) reg.push_back(p + "/temp");
            else if (n.compare(0, 8, "pm8550ve") == 0) chips.push_back(p + "/temp");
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

struct Battery {
    enum Pack { reported, series, separate };
    const std::string vendor = "/sys/class/oplus_chg/battery/battery_log_";
    const std::string header = line(vendor + "head");
    std::string supply;

    Battery() {
        const std::string dir = "/sys/class/power_supply";
        if (line(dir + "/battery/type") == "Battery") supply = dir + "/battery";
        else {
            for (const auto& p : entries(dir, "")) {
                if (line(p + "/type") == "Battery") { supply = p; break; }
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
        // OPlus' two series gauges report mean current, main voltage in the battery supply and sub voltage in the log.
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
        if (!(high > 0.) || !std::isfinite(ma)) return false;
        double mv = high;
        // Some gauges expose a series pack voltage directly, others expose highest and lowest cell voltage.
        if (sys_mv >= 6000.) mv = sys_mv;
        else if (pack != reported && high < 6000.) {
            const double first = pack == separate ? sys_mv : high;
            if (!(first > 0.) || !(low > 0. && low < 6000.)) return false;
            mv = first + low;
        }
        v.bat_w = mv * std::abs(ma) / 1e6;
        v.flow = ma < 0. ? Flow::charge : (ma > 0. ? Flow::draw : Flow::idle);
        return true;
    }

    void read(Reading& v) const {
        double uw = supply.empty() ? NAN : number(supply + "/power_now");
        if (std::isfinite(uw) && uw != 0.) v.bat_w = std::abs(uw) / 1e6;
        else {
            double uv = supply.empty() ? NAN : number(supply + "/voltage_now");
            // The OPlus MTK power supply exposes mV, the Qualcomm supply exposes µV.
            double sys_mv = uv > 100000. ? uv / 1000. : uv;
            if (!header.empty() && gauge(header, line(vendor + "content"), pack, sys_mv, v)) return;
            if (supply.empty() || line(supply + "/model_name") == "oplus battery") return;
            double ua = number(supply + "/current_now");
            if (!(uv > 0.) || !std::isfinite(ua)) return;
            v.bat_w = uv * std::abs(ua) / 1e12;
        }
        const std::string status = line(supply + "/status");
        if (v.bat_w == 0.) v.flow = Flow::idle;
        else if (status == "Charging") v.flow = Flow::charge;
        else if (status == "Discharging") v.flow = Flow::draw;
    }
};

void memory(Reading& v) {
    FILE* f = std::fopen("/proc/meminfo", "r");
    if (!f) return;
    char buf[160], key[48];
    double val, total = NAN, avail = NAN;
    while (std::fgets(buf, sizeof(buf), f)) {
        if (std::sscanf(buf, "%47[^:]: %lf", key, &val) != 2) continue;
        if (!std::strcmp(key, "MemTotal")) total = val;
        else if (!std::strcmp(key, "MemAvailable")) avail = val;
        else if (!std::strcmp(key, "GPUTotalUsed")) v.gpu_mb = val / 1024.;
    }
    std::fclose(f);
    v.ram_mb = (total - avail) / 1024.;
    if (!std::isfinite(v.gpu_mb)) v.gpu_mb = number("/sys/class/kgsl/kgsl/page_alloc") / 1048576.;
}

struct CpuLoad {
    unsigned long long prev = 0, idle = 0;
    double next() {
        unsigned long long s[8] = {};
        if (std::sscanf(line("/proc/stat").c_str(), "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
                s, s+1, s+2, s+3, s+4, s+5, s+6, s+7) < 4) return NAN;
        unsigned long long sum = 0, rest = s[3] + s[4];
        for (auto n : s) sum += n;
        double pct = prev && sum > prev && rest >= idle ?
                100. * (1. - double(rest - idle) / double(sum - prev)) : NAN;
        prev = sum;
        idle = rest;
        return pct;
    }
};
}

Meter::Meter() : worker(&Meter::poll, this) {}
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
    Sources src;
    Battery battery;
    CpuLoad cpu;
    const std::string gpu = "/sys/class/kgsl/kgsl-3d0/";
    int dsp = open("/dev/sysmon_subsystem_stats", O_RDONLY | O_CLOEXEC);
    for (;;) {
        Reading v;
        v.gpu_c = number(gpu + "temp") / 1000.;
        v.gpu_load = number(gpu + "gpu_busy_percentage");
        v.gpu_mhz = number(gpu + "gpuclk") / 1e6;
        // Qualcomm sysmon reports separate, device-wide matrix and vector engine loads.
        v.hmx = dsp_load(dsp, _IOR('q', 2, uint32_t));
        v.hvx = dsp_load(dsp, _IOR('q', 1, uint32_t));
        if (!std::isfinite(v.gpu_c)) v.gpu_c = number("/sys/kernel/gpu/gpu_tmu") / 1000.;
        if (!std::isfinite(v.gpu_load)) v.gpu_load = number("/sys/kernel/gpu/gpu_busy");
        if (!std::isfinite(v.gpu_mhz)) v.gpu_mhz = number("/sys/kernel/gpu/gpu_clock");
        v.ddr_mhz = number("/sys/devices/system/cpu/bus_dcvs/DDR/cur_freq") / 1000.;
        v.cpu_c = hottest(src.cpu);
        v.reg_c = hottest(src.reg);
        v.pmic = src.pmic;
        v.ddr_c = hottest(src.ddr);
        v.cpu_w = number(src.cpu_w) / 1e6;
        v.gpu_w = number(src.gpu_w) / 1e6;
        v.cpu_load = cpu.next();
        memory(v);
        battery.read(v);
        std::unique_lock<std::mutex> guard(lock);
        last = v;
        if (wake.wait_for(guard, std::chrono::seconds(1), [this] { return stop; })) break;
    }
    if (dsp >= 0) close(dsp);
}
