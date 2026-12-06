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
    // ALSO capture the consumed pitch: run the stage and use harmHz diagnostics? Not exposed per-block.
    // Instead: replicate the stabilizer consumption OUT of band is hard; use the layer itself.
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
    for (int s = SR, wi = 0; s+kWin <= n; s += kWin, ++wi) {
        double wp = 0; for (int j = 0; j < kWin; ++j) wp += (double)layer[s+j]*layer[s+j];
        wp /= kWin;
        if (wp < 1e-8) continue;
        double best = 0, bf = 0;
        for (double f = 55.0; f <= 150.0; f += 0.5) {
            double comb = 0;
            for (int k = 2; k <= 6; ++k) { const double a = goertzel(layer, s, s+kWin, k*f, SR); comb += 0.5*a*a; }
            if (comb > best) { best = comb; bf = f; }
        }
        // top lines 60..420 by 1 Hz scan
        double topA = 0; double topF = 0; double a120 = goertzel(layer, s, s+kWin, 120.4, SR);
        for (double f = 60.0; f <= 420.0; f += 1.0) {
            const double a = goertzel(layer, s, s+kWin, f, SR);
            if (a > topA) { topA = a; topF = f; }
        }
        printf("w%02d combF0=%5.1f frac=%.2f topLine=%5.0fHz amp=%.3f a120.4=%.3f\n", wi, bf, best/wp, topF, topA, a120);
    }
    return 0;
}
