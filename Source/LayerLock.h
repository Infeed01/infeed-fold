#pragma once
#include <juce_core/juce_core.h>
#include <vector>
#include <array>
#include <atomic>
#include <cmath>

// LAYER LOCK: allinea un layer del kick (mid / high punch) al layer del sub che arriva in sidechain.
//
// Il problema: anche se il layer "non ha basse", sotto i 300 Hz qualcosa c'è sempre. Se quella parte è
// sfasata rispetto al sub, sommati si cancellano e il kick perde potenza.
//
// Cosa fa:
//  - Polarità (0 / 180 gradi) su tutto il segnale
//  - Rotazione di fase da -90 a +90 gradi, costante su tutte le basse (circa 40-350 Hz): il transiente
//    e la parte alta del layer non vengono toccati
//  - Ritardo da -5 a +5 ms (anche negativo: c'è una latenza fissa compensata dall'host)
//  - Analisi con il sidechain: misura quanto low end aggiunge o toglie il layer adesso, e quanto ne
//    aggiungerebbe allineato al meglio. LEARN trova da solo polarità, rotazione e ritardo.
//
// Come funziona la rotazione: la banda bassa (sotto ~600 Hz) viene portata a ~3 kHz di campionamento,
// lì un trasformatore di Hilbert FIR (fase lineare) crea la versione a 90 gradi, e si somma all'originale
// solo la differenza  (cos θ - 1)·basse + sin θ·Hilbert(basse). Con θ = 0 la differenza è zero esatto:
// il segnale esce identico, solo ritardato della latenza.
class LayerLock
{
public:
    struct Settings
    {
        bool invert = false;
        float rotateDeg = 0.0f;   // -90 .. +90
        float delayMs = 0.0f;     // -maxDelayMs .. +maxDelayMs
    };

    static constexpr float maxDelayMs = 5.0f;

    void prepare (double sampleRate, int maxPreDelaySamples)
    {
        sr = sampleRate;
        R = juce::jmax (2, (int) std::lround (sr / 3000.0));
        fsd = sr / R;
        // filtro passa-basso (Kaiser) per decimazione e interpolazione: taglio ~650 Hz
        Nd = 16 * R + 1;
        hd.assign ((size_t) Nd, 0.0f);
        {
            const double fc = 650.0 / sr, M = (Nd - 1) * 0.5, beta = 8.0;
            double sum = 0.0;
            std::vector<double> t ((size_t) Nd);
            for (int k = 0; k < Nd; ++k)
            {
                const double x = k - M;
                const double sinc = x == 0.0 ? 2.0 * fc : std::sin (2.0 * juce::MathConstants<double>::pi * fc * x) / (juce::MathConstants<double>::pi * x);
                const double r = x / M;
                const double w = bessel0 (beta * std::sqrt (juce::jmax (0.0, 1.0 - r * r))) / bessel0 (beta);
                t[(size_t) k] = sinc * w; sum += t[(size_t) k];
            }
            for (int k = 0; k < Nd; ++k) hd[(size_t) k] = (float) (t[(size_t) k] / sum);
        }
        // tabella polifase per l'interpolazione: poly[p][j] = R * hd[p + j R]
        J = (Nd + R - 1) / R;
        poly.assign ((size_t) (R * J), 0.0f);
        for (int p = 0; p < R; ++p)
            for (int j = 0; j < J; ++j)
                if (p + j * R < Nd) poly[(size_t) (p * J + j)] = (float) R * hd[(size_t) (p + j * R)];

        // Hilbert FIR alla frequenza ridotta: ~42 ms di supporto, preciso fino a ~40 Hz
        Lh = juce::jmax (8, (int) std::lround (63.0 * fsd / 3000.0));
        hh.assign ((size_t) Lh + 1, 0.0f);
        for (int k = 1; k <= Lh; k += 2)
        {
            // finestra di Blackman di lunghezza 2 Lh + 3 (senza gli estremi nulli)
            const double n = (double) (k + Lh + 1), Nw = (double) (2 * Lh + 2);
            const double w = 0.42 - 0.5 * std::cos (2.0 * juce::MathConstants<double>::pi * n / Nw) + 0.08 * std::cos (4.0 * juce::MathConstants<double>::pi * n / Nw);
            hh[(size_t) k] = (float) (2.0 / (juce::MathConstants<double>::pi * k) * w);
        }

        D = (Nd - 1) + Lh * R;                     // ritardo della catena delle basse
        Dm = (int) std::lround (maxDelayMs * 0.001 * sr);
        Q = (Dm + R - 1) / R + 1;                  // ritardi analizzati (in campioni ridotti), per lato
        fade = juce::jmax (16, (int) std::lround (0.01 * sr));

        for (auto& c : ch)
        {
            c.xr.assign ((size_t) (2 * Nd), 0.0f);
            c.zr.assign ((size_t) (2 * (2 * Lh + 1)), 0.0f);
            c.wr.assign ((size_t) (2 * J), 0.0f);
            c.main.assign ((size_t) juce::nextPowerOfTwo (D + 2), 0.0f);
            c.out.assign ((size_t) juce::nextPowerOfTwo (2 * Dm + 4), 0.0f);
        }
        scPre.assign ((size_t) juce::nextPowerOfTwo (juce::jmax (16, maxPreDelaySamples + 2)), 0.0f);
        scX.assign ((size_t) (2 * Nd), 0.0f);
        scR.assign ((size_t) juce::nextPowerOfTwo (Lh + Q + 4), 0.0f);
        lagN = 2 * Q + 1;
        zdR.assign ((size_t) juce::nextPowerOfTwo (2 * Q + 4), 0.0f);
        hzR.assign (zdR.size(), 0.0f);
        c1e.assign ((size_t) lagN, 0.0); c2e.assign ((size_t) lagN, 0.0);
        c1s.assign ((size_t) lagN, 0.0); c2s.assign ((size_t) lagN, 0.0);
        emaA = 1.0 - std::exp (-1.0 / (1.5 * fsd));
        rotA = (float) (1.0 - std::exp (-1.0 / (0.03 * fsd)));
        reset();
    }

    void reset()
    {
        for (auto& c : ch)
        {
            for (auto* v : { &c.xr, &c.zr, &c.wr, &c.main, &c.out }) std::fill (v->begin(), v->end(), 0.0f);
            c.xp = c.zp = c.wp = 0; c.mp = c.op = 0;
        }
        for (auto* v : { &scPre, &scX, &scR, &zdR, &hzR }) std::fill (v->begin(), v->end(), 0.0f);
        scPreW = 0; scXp = 0; m = 0; phase = 0;
        std::fill (c1e.begin(), c1e.end(), 0.0); std::fill (c2e.begin(), c2e.end(), 0.0);
        esE = ezE = 0.0;
        // un Learn in corso non si perde se la DAW riavvia il plugin: riparte da capo al prossimo blocco
        if (learnState.load() == 1) { learnReq.store (learnUseTime ? 1 : 2); learnState.store (0); }
        learnCount = learnTotal = 0; warmCount = 0;
        first = true;
    }

    int latency() const noexcept { return D + Dm; }
    int lagCount() const noexcept { return lagN; }
    double lagStepMs() const noexcept { return 1000.0 * R / sr; }

    // io: canali del layer (vengono sostituiti dall'uscita). sc: canali del sidechain (può essere nullptr).
    // scDelay: latenza del plugin prima di questo stadio (il sidechain va ritardato uguale).
    // neutral: bypass del plugin -> polarità, rotazione e ritardo tornano a zero (dolcemente).
    void process (float* const* io, int nch, const float* const* sc, int scCh, int n, int scDelay, const Settings& s, bool neutral)
    {
        nch = juce::jlimit (1, 2, nch);
        const double th = neutral ? 0.0 : juce::degreesToRadians ((double) juce::jlimit (-90.0f, 90.0f, s.rotateDeg));
        const float cT = (float) std::cos (th), sT = (float) std::sin (th);
        const float polT = (! neutral && s.invert) ? -1.0f : 1.0f;
        const int dT = neutral ? 0 : juce::jlimit (-Dm, Dm, (int) std::lround (s.delayMs * 0.001 * sr));
        if (first) { cNow = cT; sNow = sT; polNow = polT; dCur = dNext = dT; fadePos = 0; first = false; }
        cTarget = cT; sTarget = sT;   // la rotazione segue il valore voluto con un filtro (nessun salto)
        if (fadePos == 0 && dT != dCur) { dNext = dT; fadePos = 1; }
        const float polStep = 1.0f / (float) fade;
        scDelay = juce::jlimit (0, (int) scPre.size() - 2, scDelay);
        const int preMask = (int) scPre.size() - 1;

        const int lr = learnReq.exchange (0);
        if (lr != 0)
        {
            learnUseTime = lr == 1;
            if (warmCount >= (int) (1.5 * fsd))
            {
                // l'analisi continua (quella del display) ha gia' abbastanza sub: risultato subito, senza attese
                learnProgress.store (1.0f);
                finishLearn (c1e, c2e, esE, ezE);
            }
            else
            {
                std::fill (c1s.begin(), c1s.end(), 0.0); std::fill (c2s.begin(), c2s.end(), 0.0);
                esS = ezS = 0.0; learnCount = learnTotal = 0;
                learnState.store (1); learnProgress.store (0.0f);
            }
        }

        for (int i = 0; i < n; ++i)
        {
            // ---- ingresso: storia per la decimazione e ritardo del percorso principale
            for (int c = 0; c < nch; ++c)
            {
                auto& C = ch[(size_t) c];
                const float x = io[c][i];
                C.xr[(size_t) C.xp] = x; C.xr[(size_t) (C.xp + Nd)] = x;
                if (++C.xp >= Nd) C.xp = 0;
                C.main[(size_t) C.mp] = x; C.mp = (C.mp + 1) & ((int) C.main.size() - 1);
            }
            {
                float v = 0.0f;
                if (sc != nullptr && scCh > 0) { for (int c = 0; c < scCh; ++c) v += sc[c][i]; v /= (float) scCh; }
                scPre[(size_t) scPreW] = v;
                const float vd = scPre[(size_t) ((scPreW - scDelay) & preMask)];
                scPreW = (scPreW + 1) & preMask;
                scX[(size_t) scXp] = vd; scX[(size_t) (scXp + Nd)] = vd;
                if (++scXp >= Nd) scXp = 0;
            }

            if (phase == 0) decimatedTick (nch);

            // ---- uscita: ritardo + basse ruotate (interpolazione polifase)
            if (polNow != polT) polNow = polNow < polT ? juce::jmin (polT, polNow + 2.0f * polStep) : juce::jmax (polT, polNow - 2.0f * polStep);
            for (int c = 0; c < nch; ++c)
            {
                auto& C = ch[(size_t) c];
                const float* pp = poly.data() + phase * J;
                const float* wv = C.wr.data() + C.wp;          // wv[J-1] = w più recente
                float u = 0.0f;
                for (int j = 0; j < J; ++j) u += pp[j] * wv[J - 1 - j];
                const int mask = (int) C.main.size() - 1;
                const float xd = C.main[(size_t) ((C.mp - 1 - D) & mask)];
                const float y = polNow * (xd + u);
                const int omask = (int) C.out.size() - 1;
                C.out[(size_t) C.op] = y;
                auto tap = [&] (int d) { return C.out[(size_t) ((C.op - (Dm + d)) & omask)]; };
                float o = tap (dCur);
                if (fadePos > 0)
                {
                    const float a = (float) fadePos / (float) fade;
                    o += a * (tap (dNext) - o);
                }
                C.op = (C.op + 1) & omask;
                io[c][i] = o;
            }
            if (fadePos > 0 && ++fadePos > fade) { dCur = dNext; fadePos = 0; }
            if (++phase >= R) phase = 0;
        }
        polForMeter = polT; dForMeter = dT; cForMeter = cT; sForMeter = sT;
        publish();
    }

    // ---------- comandi e letture (thread qualsiasi) ----------
    std::atomic<int> learnReq { 0 };            // 1 = learn completo, 2 = solo fase (niente ritardo)
    std::atomic<int> learnState { 0 };          // 0 fermo, 1 ascolta, 2 fatto, 3 niente sidechain, 4 il layer non ha basse
    std::atomic<float> learnProgress { 0.0f };
    std::atomic<bool> resultReady { false };
    std::atomic<float> resInvert { 0.0f }, resRotate { 0.0f }, resDelayMs { 0.0f };
    // misure: 99 = niente sidechain
    std::atomic<float> nowDb { 99.0f }, bestDb { 99.0f }, corrNow { 2.0f }, layerRelDb { -99.0f };
    static constexpr int maxLags = 64;
    std::array<std::atomic<float>, maxLags> viewProj {}, viewEnv {};
    std::atomic<int> viewN { 0 };

private:
    static double bessel0 (double x)
    {
        double s = 1.0, t = 1.0;
        for (int k = 1; k < 40; ++k) { t *= (x / (2.0 * k)) * (x / (2.0 * k)); s += t; if (t < 1.0e-12 * s) break; }
        return s;
    }

    void decimatedTick (int nch)
    {
        // rotazione che scorre verso il valore voluto
        cNow += rotA * (cTarget - cNow); sNow += rotA * (sTarget - sNow);
        float zdM = 0.0f, hzM = 0.0f;
        for (int c = 0; c < nch; ++c)
        {
            auto& C = ch[(size_t) c];
            // z = passa-basso decimato (finestra contigua grazie al buffer doppio)
            const float* xw = C.xr.data() + C.xp;   // xw[Nd-1] = campione più recente
            float z = 0.0f;
            for (int k = 0; k < Nd; ++k) z += hd[(size_t) k] * xw[Nd - 1 - k];
            const int Lz = 2 * Lh + 1;
            C.zr[(size_t) C.zp] = z; C.zr[(size_t) (C.zp + Lz)] = z;
            if (++C.zp >= Lz) C.zp = 0;
            const float* zw = C.zr.data() + C.zp;   // zw[Lz-1] = z[m], zw[Lz-1-Lh] = z[m-Lh]
            const float zd = zw[Lz - 1 - Lh];
            float hz = 0.0f;
            for (int k = 1; k <= Lh; k += 2) hz += hh[(size_t) k] * (zw[Lz - 1 - Lh - k] - zw[Lz - 1 - Lh + k]);
            const float w = (cNow - 1.0f) * zd + sNow * hz;
            C.wr[(size_t) C.wp] = w; C.wr[(size_t) (C.wp + J)] = w;
            if (++C.wp >= J) C.wp = 0;
            zdM += zd; hzM += hz;
        }
        zdM /= (float) nch; hzM /= (float) nch;

        // ---- analisi (mono): sidechain decimato, ritardato come il layer (Hilbert) e di Q per i ritardi negativi
        float s = 0.0f;
        for (int k = 0; k < Nd; ++k) s += hd[(size_t) k] * scX[(size_t) (scXp + Nd - 1 - k)];
        const int sMask = (int) scR.size() - 1, zMask = (int) zdR.size() - 1;
        scR[(size_t) (m & sMask)] = s;
        zdR[(size_t) (m & zMask)] = zdM; hzR[(size_t) (m & zMask)] = hzM;
        const float sa = scR[(size_t) ((m - Lh - Q) & sMask)];
        const float la = zdR[(size_t) ((m - Q) & zMask)];   // layer a ritardo 0, per l'energia
        ++m;
        // layer ritardato di d (d da -Q a +Q): indice m-1-Q-d
        const double a = emaA;
        esE += a * ((double) sa * sa - esE);
        ezE += a * ((double) la * la - ezE);
        if (sa * sa > 1.0e-7f) { if (warmCount < (1 << 30)) ++warmCount; }
        const bool learning = learnState.load (std::memory_order_relaxed) == 1;
        if (learning) { esS += (double) sa * sa; ezS += (double) la * la; }
        for (int d = -Q; d <= Q; ++d)
        {
            const int idx = (m - 1 - Q - d) & zMask;
            const double p1 = (double) sa * zdR[(size_t) idx], p2 = (double) sa * hzR[(size_t) idx];
            auto& e1 = c1e[(size_t) (d + Q)]; auto& e2 = c2e[(size_t) (d + Q)];
            e1 += a * (p1 - e1); e2 += a * (p2 - e2);
            if (learning) { c1s[(size_t) (d + Q)] += p1; c2s[(size_t) (d + Q)] += p2; }
        }
        if (learning)
        {
            ++learnTotal;
            if (sa * sa > 1.0e-7f) ++learnCount;
            const int need = (int) (1.5 * fsd);
            learnProgress.store (juce::jlimit (0.0f, 1.0f, (float) learnCount / (float) need));
            if (learnCount >= need) finishLearn (c1s, c2s, esS, ezS);
            else if (learnTotal > (int) (12.0 * fsd)) learnState.store (3);   // 12 s senza abbastanza sub in sidechain
        }
    }

    // miglior allineamento dalle correlazioni: ritardo (in campioni ridotti, frazionario) e rotazione.
    // Il ritardo sposta anche il transiente: si usa solo se rende davvero di più (>= 0.25 dB rispetto alla
    // sola rotazione) e, a parità quasi esatta di energia (0.1 dB), vince il ritardo più piccolo.
    struct Best { double lag = 0.0, theta = 0.0, mag = 0.0; };
    Best findBest (const std::vector<double>& C1, const std::vector<double>& C2, double es, double ez, bool useTime) const
    {
        auto mag = [&] (int k) { return std::hypot (C1[(size_t) k], C2[(size_t) k]); };
        auto energy = [&] (double x) { return juce::jmax (1.0e-30, es + ez + 2.0 * x); };
        Best b; b.lag = 0.0; b.theta = std::atan2 (C2[(size_t) Q], C1[(size_t) Q]); b.mag = mag (Q);
        if (! useTime) return b;
        const int lim = juce::jmin (Q - 1, (int) std::floor ((double) Dm / R));
        double mx = 0.0; int kmx = Q;
        for (int k = Q - lim; k <= Q + lim; ++k) if (mag (k) > mx) { mx = mag (k); kmx = k; }
        if (10.0 * std::log10 (energy (mx) / energy (b.mag)) < 0.25) return b;
        const double xth = (energy (mx) * std::pow (10.0, -0.01) - es - ez) * 0.5;
        int k0 = kmx;
        for (int r = 0; r <= lim; ++r)
        {
            if (mag (Q - r) >= xth) { k0 = Q - r; break; }
            if (mag (Q + r) >= xth) { k0 = Q + r; break; }
        }
        double frac = 0.0;
        if (k0 == kmx)
        {
            const double ym = mag (k0 - 1), y0 = mag (k0), yp = mag (k0 + 1), den = ym - 2.0 * y0 + yp;
            if (den < 0.0) frac = juce::jlimit (-0.5, 0.5, 0.5 * (ym - yp) / den);
        }
        const int ka = frac >= 0.0 ? k0 : k0 - 1;
        const double t = frac >= 0.0 ? frac : 1.0 + frac;
        const double c1 = C1[(size_t) ka] + t * (C1[(size_t) ka + 1] - C1[(size_t) ka]);
        const double c2 = C2[(size_t) ka] + t * (C2[(size_t) ka + 1] - C2[(size_t) ka]);
        b.lag = juce::jlimit ((double) -lim, (double) lim, (k0 - Q) + frac);
        b.theta = std::atan2 (c2, c1); b.mag = std::hypot (c1, c2);
        return b;
    }

    void finishLearn (const std::vector<double>& C1, const std::vector<double>& C2, double es, double ez)
    {
        if (ez < 1.0e-4 * es || (ez < 1.0e-9 && &C1 == &c1s) || ez <= 1.0e-20) { learnState.store (4); return; }
        const auto b = findBest (C1, C2, es, ez, learnUseTime);
        double th = b.theta; bool inv = false;
        if (th > juce::MathConstants<double>::halfPi) { th -= juce::MathConstants<double>::pi; inv = true; }
        else if (th < -juce::MathConstants<double>::halfPi) { th += juce::MathConstants<double>::pi; inv = true; }
        resInvert.store (inv ? 1.0f : 0.0f);
        resRotate.store ((float) juce::radiansToDegrees (th));
        resDelayMs.store (juce::jlimit (-maxDelayMs, maxDelayMs, (float) (b.lag * R * 1000.0 / sr)));
        resultReady.store (true);
        learnState.store (2);
    }

    void publish()
    {
        const double floor = 1.0e-8;   // circa -80 dB: sotto non c'è sidechain
        viewN.store (juce::jmin (maxLags, lagN));
        if (esE < floor)
        {
            nowDb.store (99.0f); bestDb.store (99.0f); corrNow.store (2.0f); layerRelDb.store (-99.0f);
            return;
        }
        const double ez = juce::jmax (ezE, 1.0e-20);
        // ritardo attuale in campioni ridotti (frazionario)
        const double lag = juce::jlimit ((double) -Q, (double) Q, (double) dForMeter / R);
        const double f = lag + Q; const int k = juce::jlimit (0, lagN - 2, (int) std::floor (f)); const double t = f - k;
        const double c1 = c1e[(size_t) k] + t * (c1e[(size_t) k + 1] - c1e[(size_t) k]);
        const double c2 = c2e[(size_t) k] + t * (c2e[(size_t) k + 1] - c2e[(size_t) k]);
        const double cn = polForMeter * (cForMeter * c1 + sForMeter * c2);
        const auto b = findBest (c1e, c2e, esE, ez, true);
        nowDb.store ((float) (10.0 * std::log10 (juce::jmax (1.0e-6, (esE + ez + 2.0 * cn) / esE))));
        bestDb.store ((float) (10.0 * std::log10 (juce::jmax (1.0e-6, (esE + ez + 2.0 * b.mag) / esE))));
        corrNow.store ((float) juce::jlimit (-1.0, 1.0, cn / std::sqrt (esE * ez)));
        layerRelDb.store ((float) (10.0 * std::log10 (ez / esE)));
        const double norm = std::sqrt (esE * ez);
        for (int j = 0; j < juce::jmin (maxLags, lagN); ++j)
        {
            viewProj[(size_t) j].store ((float) juce::jlimit (-1.0, 1.0, polForMeter * (cForMeter * c1e[(size_t) j] + sForMeter * c2e[(size_t) j]) / norm));
            viewEnv[(size_t) j].store ((float) juce::jlimit (0.0, 1.0, std::hypot (c1e[(size_t) j], c2e[(size_t) j]) / norm));
        }
    }

    struct Chan
    {
        std::vector<float> xr, zr, wr, main, out;
        int xp = 0, zp = 0, wp = 0, mp = 0, op = 0;
    };
    std::array<Chan, 2> ch;
    std::vector<float> hd, poly, hh;
    std::vector<float> scPre, scX, scR, zdR, hzR;
    std::vector<double> c1e, c2e, c1s, c2s;
    double sr = 48000.0, fsd = 3000.0, emaA = 0.0, esE = 0.0, ezE = 0.0, esS = 0.0, ezS = 0.0;
    int R = 16, Nd = 257, J = 17, Lh = 63, D = 0, Dm = 240, Q = 16, lagN = 33, fade = 480;
    int phase = 0, m = 0, scPreW = 0, scXp = 0;
    int dCur = 0, dNext = 0, fadePos = 0;
    int learnCount = 0, learnTotal = 0, warmCount = 0;
    bool learnUseTime = true, first = true;
    float cNow = 1.0f, sNow = 0.0f, cTarget = 1.0f, sTarget = 0.0f, polNow = 1.0f, rotA = 0.01f;
    float polForMeter = 1.0f, cForMeter = 1.0f, sForMeter = 0.0f; int dForMeter = 0;
};
