#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include "Curve.h"
#include <vector>

// Cronologia delle modifiche fatte dall'interfaccia (Cmd+Z / Cmd+Shift+Z).
// Registra solo i gesti dell'utente (knob, selettori, curve, frecce), non l'automazione dell'host.
// Vive nel processore, così resta valida anche se chiudi e riapri la finestra del plugin.
struct UndoHistory
{
    enum Kind { Param, Curve, RumbleCurve };
    struct Edit
    {
        Kind kind = Param; juce::String id; float before = 0, after = 0;
        std::vector<curve::Node> cBefore, cAfter;
        double time = 0;
    };
    std::vector<Edit> undo, redo;
    static constexpr size_t maxSteps = 200;

    static double now() { return juce::Time::getMillisecondCounterHiRes() * 0.001; }

    void push (Edit e)
    {
        e.time = now();
        undo.push_back (std::move (e));
        if (undo.size() > maxSteps) undo.erase (undo.begin());
        redo.clear();
    }
    // modifiche ravvicinate dello stesso controllo (trascinare un punto, premere più volte una freccia) = un solo passo
    Edit* mergeable (Kind k, const juce::String& id, double windowS = 0.8)
    {
        if (undo.empty() || ! redo.empty()) return nullptr;
        auto& e = undo.back();
        return (e.kind == k && e.id == id && now() - e.time < windowS) ? &e : nullptr;
    }
};
