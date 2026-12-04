#include "../Source/PluginProcessor.h"
#include "../Source/PluginEditor.h"
#include <cstdio>
#include <thread>
#include <atomic>

// Usa l'editor della curva come un utente (click, trascinamenti, doppio click, click destro, matita, forme)
// mentre l'audio gira su un altro thread. Con AddressSanitizer si ferma al primo accesso sbagliato.

template <typename T> static void findAll (juce::Component& c, std::vector<T*>& out)
{
    if (auto* t = dynamic_cast<T*> (&c)) out.push_back (t);
    for (auto* ch : c.getChildren()) findAll (*ch, out);
}

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    const int iterations = argc > 1 ? atoi (argv[1]) : 20000;
    FoldProcessor p;
    const double sr = 44100; const int B = 256;
    p.prepareToPlay (sr, B);
    { auto* prm = p.apvts.getParameter ("curveOn"); prm->setValueNotifyingHost (1.0f); }

    std::atomic<bool> run { true };
    std::thread audio ([&]
    {
        juce::AudioBuffer<float> buf (2, B); juce::MidiBuffer m; double ph = 0; long n = 0;
        while (run)
        {
            for (int i = 0; i < B; ++i, ++n)
            {
                const int k = (int) (n % 11025); const double t = k / sr;
                ph += 2 * M_PI * (45 + 150 * std::exp (-t * 30)) / sr;
                const float x = (float) (0.9 * std::sin (ph) * std::exp (-t * 8));
                buf.setSample (0, i, x); buf.setSample (1, i, x);
            }
            p.processBlock (buf, m);
            for (int c = 0; c < 2; ++c) for (int i = 0; i < B; ++i) if (! std::isfinite (buf.getSample (c, i))) { printf ("NaN in uscita!\n"); std::abort(); }
        }
    });

    std::thread host ([&]
    {
        juce::Random r2 (7); juce::MemoryBlock mb;
        while (run)
        {
            const int a = r2.nextInt (10);
            if (a < 2) p.setCurrentProgram (r2.nextInt (p.getNumPrograms()));
            else if (a < 3) { p.getStateInformation (mb); p.setStateInformation (mb.getData(), (int) mb.getSize()); }
            else
            {
                // parametri a caso, con più peso sul Punch Pitch (cambia latenza e percorso mentre l'audio gira)
                static const char* ids[] = { "pitchOn", "pitchMode", "pitchPos", "pitchSemi", "pitchGlide", "pitchMix", "sub", "os", "rumbleOn", "curveDest", "envDest", "lfoDest", "envOn", "lfoOn" };
                auto* prm = r2.nextInt (3) == 0 ? p.getParameters()[r2.nextInt (p.getParameters().size())]
                                                : p.apvts.getParameter (ids[r2.nextInt ((int) std::size (ids))]);
                prm->setValueNotifyingHost (r2.nextFloat());
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (3));
        }
    });

    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* fe = dynamic_cast<FoldEditor*> (ed.get());
    fe->setVisible (true);
    fe->showPage (2);
    std::vector<CurveEditor*> eds; findAll (*fe, eds);
    std::vector<juce::ComboBox*> boxes; findAll (*fe, boxes);
    std::vector<juce::Button*> buttons; findAll (*fe, buttons);
    if (eds.empty()) { printf ("editor curva non trovato\n"); return 1; }
    auto* ce = eds[0];
    printf ("editor %dx%d, %zu combo, %zu pulsanti\n", ce->getWidth(), ce->getHeight(), boxes.size(), buttons.size());

    auto src = juce::Desktop::getInstance().getMainMouseSource();
    juce::Random rnd (argc > 2 ? atoi (argv[2]) : 42);
    auto ev = [&] (juce::Point<float> pos, juce::ModifierKeys mods, int clicks, bool dragged)
    {
        return juce::MouseEvent (src, pos, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, ce, ce, juce::Time::getCurrentTime(),
                                 pos, juce::Time::getCurrentTime(), clicks, dragged);
    };
    auto rp = [&] { return juce::Point<float> (rnd.nextFloat() * (float) ce->getWidth(), rnd.nextFloat() * (float) ce->getHeight()); };

    for (int it = 0; it < iterations; ++it)
    {
        const int a = rnd.nextInt (100);
        const auto pos = rp();
        juce::ModifierKeys mods = rnd.nextInt (10) == 0 ? juce::ModifierKeys (juce::ModifierKeys::shiftModifier | juce::ModifierKeys::leftButtonModifier)
                                                       : juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier);
        if (a < 50)          // click + trascinamento
        {
            ce->mouseDown (ev (pos, mods, 1, false));
            auto q = pos;
            for (int k = 0, nk = rnd.nextInt (8); k < nk; ++k)
            {
                q += { rnd.nextFloat() * 60 - 30, rnd.nextFloat() * 60 - 30 }; ce->mouseDrag (ev (q, mods, 1, true));
                juce::MessageManager::getInstance()->runDispatchLoopUntil (1);   // timer dell'editor durante il trascinamento
                auto img = fe->createComponentSnapshot (fe->getLocalBounds()); juce::ignoreUnused (img);
            }
            ce->mouseUp (ev (q, mods, 1, true));
        }
        else if (a < 62)     // doppio click (due mouseDown come in un host vero)
        {
            ce->mouseDown (ev (pos, mods, 1, false)); ce->mouseUp (ev (pos, mods, 1, false));
            ce->mouseDown (ev (pos, mods, 2, false));
            ce->mouseDoubleClick (ev (pos, mods, 2, false));
            if (rnd.nextBool()) ce->mouseDrag (ev (pos + juce::Point<float> (5, 5), mods, 2, true));
            ce->mouseUp (ev (pos, mods, 2, false));
        }
        else if (a < 70)     // click destro
        {
            juce::ModifierKeys rm (juce::ModifierKeys::rightButtonModifier);
            ce->mouseDown (ev (pos, rm, 1, false)); ce->mouseDrag (ev (pos + juce::Point<float> (3, 3), rm, 1, true)); ce->mouseUp (ev (pos, rm, 1, false));
        }
        else if (a < 80) ce->mouseMove (ev (pos, {}, 0, false));
        else if (a < 90)     // combo: forme, griglia, destinazione, sync
        {
            auto* b = boxes[(size_t) rnd.nextInt ((int) boxes.size())];
            if (b->getNumItems() > 0) b->setSelectedItemIndex (rnd.nextInt (b->getNumItems()), juce::sendNotificationSync);
        }
        else                 // pulsanti: matita, snap, inverti, specchia, azzera, pagine...
        {
            auto* b = buttons[(size_t) rnd.nextInt ((int) buttons.size())];
            if (b->getButtonText() == "Carica IR...") continue;
            b->triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (1);
            fe->showPage (2);
        }
        if (it % 50 == 0)
        {
            juce::MessageManager::getInstance()->runDispatchLoopUntil (2);   // timer dell'editor
            auto img = fe->createComponentSnapshot (fe->getLocalBounds());  // disegno
            juce::ignoreUnused (img);
        }
        if (it % 500 == 0) { juce::MemoryBlock mb; p.getStateInformation (mb); p.setStateInformation (mb.getData(), (int) mb.getSize()); }
        if (it % 777 == 0) p.setCurrentProgram (rnd.nextInt (p.getNumPrograms()));
    }
    run = false; audio.join(); host.join();
    printf ("fuzz finito: %d azioni senza errori\n", iterations);
    return 0;
}
