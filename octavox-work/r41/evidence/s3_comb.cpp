// R41 probe: the comb f0 series for S3 under the R41 law (test-metric replica)
#include "octavox/low_end.hpp"
#include "octavox/dsp.hpp"
#include <cstdio>
#include <cmath>
#include <vector>
#include <algorithm>
using namespace octavox;
static double goertzel(const std::vector<float>& x, int from, int to, double f, double fs) {
    const double w = 2.0*3.14159265358979323846*f/fs, coeff = 2.0*std::cos(w);
    double s1 = 0, s2 = 0;
    for (int i = from; i < to; ++i) { const double s0 = x[i]+coeff*s1-s2; s2 = s1; s1 = s0; }
    const double p = s1*s1+s2*s2-coeff*s1*s2;
    return 2.0*std::sqrt(p>0?p:0)/(to-from);
}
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
    std::vector<double> estHz, estConf;
    for (int i = 0; i < n; i += kBlk) {
        const float* in[1] = {x.data()+i}; float* o[1] = {eng.data()+i};
        m.process(in, o, 1, kBlk);
        estHz.push_back(m.lastEstimateHz()); estConf.push_back(1.0-m.lastEstimateCmndfMin());
    }
    std::vector<float> buf = x;
    LowEndStage st; st.prepare(SR);
    LowEndParams p; p.harmOn = true; p.harmLevelDb = 0.0; p.harmShape = 0.5; p.lowDuck = 0.0;
    st.setParams(p);
    for (int b = 0; b < n/kBlk; ++b) {
        st.setPitchSource(estHz[b], estConf[b]);
        float* ch[1] = {buf.data()+b*kBlk}; st.process(ch, 1, kBlk);
    }
    std::vector<float> layer(n);
    for (int i = 0; i < n; ++i) layer[i] = buf[i]-x[i];
    const int kWin = 2400;
    std::vector<double> fracs, f0s, onFrac;
    for (int s = SR; s+kWin <= n; s += kWin) {
        double wp = 0; for (int j = 0; j < kWin; ++j) wp += (double)layer[s+j]*layer[s+j];
        wp /= kWin;
        if (wp < 1e-8) continue;
        double best = 0, bf = 0;
        for (double f = 55.0; f <= 150.0; f += 0.5) {
            double comb = 0;
            for (int k = 2; k <= 6; ++k) { const double a = goertzel(layer, s, s+kWin, k*f, SR); comb += 0.5*a*a; }
            if (comb > best) { best = comb; bf = f; }
        }
        fracs.push_back(best/wp); f0s.push_back(bf);
    }
    double mean = 0; for (double f : f0s) mean += f; mean /= f0s.size();
    double var = 0; for (double f : f0s) var += (f-mean)*(f-mean);
    printf("windows=%zu mean=%.1f std=%.2f\n", f0s.size(), mean, std::sqrt(var/f0s.size()));
    printf("f0 series:");
    for (double f : f0s) printf(" %.1f", f);
    printf("\nfracs:");
    for (double v : fracs) printf(" %.2f", v);
    printf("\n");
    return 0;
}
