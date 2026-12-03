#pragma once
#include <juce_core/juce_core.h>
#include <vector>
#include <cmath>
#include <algorithm>

// Curva "stile LFO di Serum": nodi liberi (x 0..1, y -1..+1) e una curvatura per ogni tratto.
namespace curve
{
    struct Node { float x = 0, y = 0, t = 0; };   // t = curvatura del tratto che PARTE da questo nodo (-1..+1)

    inline float bend (float u, float t) noexcept
    {
        if (std::abs (t) < 1e-3f) return u;
        const float k = 1.0f + std::abs (t) * 6.0f;
        return t > 0 ? std::pow (u, k) : 1.0f - std::pow (1.0f - u, k);
    }

    inline float eval (const std::vector<Node>& n, float x) noexcept
    {
        if (n.empty()) return 0.0f;
        if (x <= n.front().x) return n.front().y;
        if (x >= n.back().x) return n.back().y;
        for (size_t i = 0; i + 1 < n.size(); ++i)
            if (x <= n[i + 1].x)
            {
                const float w = n[i + 1].x - n[i].x;
                const float u = w > 1e-6f ? (x - n[i].x) / w : 1.0f;
                return n[i].y + (n[i + 1].y - n[i].y) * bend (u, n[i].t);
            }
        return n.back().y;
    }

    inline juce::String toString (const std::vector<Node>& n)
    {
        juce::StringArray s;
        for (auto& p : n) s.add (juce::String (p.x, 4) + "," + juce::String (p.y, 4) + "," + juce::String (p.t, 3));
        return s.joinIntoString (";");
    }

    inline std::vector<Node> fromString (const juce::String& str)
    {
        std::vector<Node> n;
        for (auto& part : juce::StringArray::fromTokens (str, ";", ""))
        {
            auto v = juce::StringArray::fromTokens (part, ",", "");
            if (v.size() >= 2) n.push_back ({ juce::jlimit (0.0f, 1.0f, v[0].getFloatValue()), juce::jlimit (-1.0f, 1.0f, v[1].getFloatValue()),
                                             v.size() > 2 ? juce::jlimit (-1.0f, 1.0f, v[2].getFloatValue()) : 0.0f });
        }
        std::sort (n.begin(), n.end(), [] (const Node& a, const Node& b) { return a.x < b.x; });
        if (n.size() < 2) n = { { 0, 0, 0 }, { 1, 0, 0 } };
        n.front().x = 0.0f; n.back().x = 1.0f;
        return n;
    }

    inline std::vector<Node> flat() { return { { 0, 0, 0 }, { 1, 0, 0 } }; }

    // forme pronte
    inline const char* const shapeNames[] = { "Piatta", "Sale (coda sporca)", "Scende (attacco sporco)", "Corpo", "Punch + coda",
                                              "Rimbalzo", "Gradini", "Esplosione finale" };
    inline std::vector<Node> shape (int i)
    {
        switch (i)
        {
            case 1: return { { 0, -0.6f, 0.4f }, { 1, 0.8f, 0 } };
            case 2: return { { 0, 0.8f, -0.4f }, { 1, -0.4f, 0 } };
            case 3: return { { 0, -0.5f, -0.5f }, { 0.35f, 0.7f, 0.5f }, { 1, -0.3f, 0 } };
            case 4: return { { 0, 0.7f, 0.6f }, { 0.15f, -0.3f, -0.4f }, { 0.6f, 0.6f, 0.3f }, { 1, 0.2f, 0 } };
            case 5: return { { 0, 0.6f, 0.5f }, { 0.25f, -0.4f, -0.5f }, { 0.5f, 0.4f, 0.5f }, { 0.75f, -0.3f, -0.5f }, { 1, 0.2f, 0 } };
            case 6: return { { 0, -0.5f, 0 }, { 0.249f, -0.5f, 0 }, { 0.25f, 0.0f, 0 }, { 0.499f, 0.0f, 0 }, { 0.5f, 0.5f, 0 }, { 0.749f, 0.5f, 0 }, { 0.75f, 1.0f, 0 }, { 1, 1.0f, 0 } };
            case 7: return { { 0, -0.3f, 0.8f }, { 0.8f, 0.2f, 0.7f }, { 1, 1.0f, 0 } };
            default: return flat();
        }
    }
}
