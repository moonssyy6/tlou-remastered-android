// SPDX-License-Identifier: GPL-2.0-or-later
// Decide quando gerar quadros, comparando o FPS real com e sem FG.
#pragma once
namespace fg {
enum Quality { Ultra=0, Balanced=1, High=2 };
struct Params { int blockPx, topLod; };
inline Params params(Quality q) {
    return q==Ultra ? Params{32,3} : q==Balanced ? Params{16,4} : Params{8,4};
}
struct Governor {
    Quality userMax = Balanced, level = Balanced;
    const char* reason = "medindo base";   // gravar no log quando mudar
    enum State { Baseline, Active, Cooldown } state = Baseline;
    double base = 0, sum = 0; int n = 0, skip = 5, windows = 0, badRun = 0, wait = 0;

    void go(State s, const char* why) { state=s; reason=why; sum=0; n=0; skip=5; badRun=0; wait=0; }
    Quality quality(int thermal) const {
        Quality q = level < userMax ? level : userMax;
        return thermal >= 2 ? Ultra : q;
    }
    // intervalMs: entre quadros REAIS. thermal: AThermal_getCurrentThermalStatus().
    // Retorna true se o próximo quadro deve ter interpolação.
    bool update(double intervalMs, int thermal, float badRatio) {
        if (thermal >= 3) { go(Cooldown,"temperatura"); return false; }
        if (state==Cooldown) { if (++wait >= 600) { level=userMax; go(Baseline,"nova medição"); } return false; }
        badRun = (state==Active && badRatio > .35f) ? badRun+1 : 0;
        if (badRun >= 8) { go(Cooldown,"muitos artefatos"); return false; }
        if (skip > 0) { --skip; return state==Active; }
        if (intervalMs < 200) { sum += intervalMs; ++n; }   // ignora loading/hitch
        if (n < 60) return state==Active;
        double avg = sum/n; sum=0; n=0;
        if (state==Baseline) { base=avg; windows=0; go(Active,"ativo"); return true; }
        if (base/avg < .75) {                  // FPS real caiu mais de 25%
            if (quality(thermal) > Ultra) { level = Quality(quality(thermal)-1); go(Baseline,"custo: qualidade menor"); }
            else go(Cooldown,"sem ganho suficiente");
            return false;
        }
        if (++windows >= 10) { go(Baseline,"rechecando base"); return false; }
        return true;
    }
};
}
