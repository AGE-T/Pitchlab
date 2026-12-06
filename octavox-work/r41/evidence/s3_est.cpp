#include "octavox/dsp.hpp"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>
using namespace octavox;
int main() {
    const int SR = 48000, kBlk = 64, n = SR*3;
    std::vector<float> x(n, 0.f);
    unsigned rng = 20240501u + 2u;
    for (int i = 0; i < n; ++i) {
        const double t = (double)i/SR, ph = std::fmod(45.0*t,1.0), kb = std::fmod(t,0.5);
        const double kick = (kb<0.25)?std::sin(2.0*3.14159265358979323846*55.0*kb)*std::exp(-kb/0.060):0.0;
        rng = rng*1664525u+1013904223u;
        x[i] = (float)(0.35*(2.0*ph-1.0)+0.35*kick+0.010*(((rng>>8)&0xFFFF)/32768.0-1.0));
    }
    MultichannelShifter m; Config cfg; m.prepare(cfg, 1);
    std::vector<float> eng(n, 0.f);
    std::vector<double> est;
    for (int i = 0; i < n; i += kBlk) {
        const float* in[1] = {x.data()+i}; float* o[1] = {eng.data()+i};
        m.process(in, o, 1, kBlk);
        est.push_back(m.lastEstimateHz());
    }
    // print the median est per 50ms comb window (last 2s), same windows as the comb
    for (int s = SR, wi = 0; s + 2400 <= n; s += 2400, ++wi) {
        std::vector<double> w;
        for (int b = s/kBlk; b < (s+2400)/kBlk; ++b) if (est[b] > 0) w.push_back(est[b]);
        std::sort(w.begin(), w.end());
        printf("w%02d medEst=%6.1f  (n=%zu %s)\n", wi, w.empty()?0:w[w.size()/2], w.size(), w.empty()?"EMPTY":"");
    }
    return 0;
}
