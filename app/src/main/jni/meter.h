#pragma once
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

enum class Flow : uint32_t { unknown, charge, draw, idle };

struct Reading {
    double gpu_c = NAN, gpu_load = NAN, gpu_mhz = NAN, gpu_w = NAN;
    double reg_c = NAN, gpu_mb = NAN, ddr_mhz = NAN, ddr_mts = NAN, ddr_c = NAN;
    double cpu_c = NAN, cpu_load = NAN, cpu_w = NAN, ram_mb = NAN;
    double hmx = NAN, hvx = NAN;
    double bat_w = NAN;
    Flow flow = Flow::unknown;
    uint32_t pmic = 0;
};

class Meter {
public:
    explicit Meter(int fd = -1);
    ~Meter();
    Reading read();
    static void serve(int fd);

private:
    void poll();
    std::mutex lock;
    std::condition_variable wake;
    bool stop = false;
    Reading last;
    const int peer;
    std::thread worker;
};
