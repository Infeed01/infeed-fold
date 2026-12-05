#include "WebEditor.h"
#include "BinaryData.h"

namespace
{
    // Windows: usa WebView2 (Edge) incluso nel plugin; i dati del browser vanno in una cartella scrivibile
    juce::WebBrowserComponent::Options platformOptions()
    {
        juce::WebBrowserComponent::Options o;
       #if JUCE_WINDOWS
        o = o.withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
             .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2{}
                 .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("INFEED FORGE KICK"))
                 .withStatusBarDisabled()
                 .withBuiltInErrorPageDisabled()
                 .withBackgroundColour (juce::Colour (0xff121314)));
       #endif
        return o;
    }
}

WebEditor::WebEditor (FoldProcessor& p)
    : AudioProcessorEditor (p), proc (p), bridge (p),
      web (platformOptions()
               .withNativeIntegrationEnabled()
               .withKeepPageLoadedWhenBrowserIsHidden()
               .withResourceProvider ([this] (const juce::String& url) { return getResource (url); })
               .withEventListener ("ui", [this] (juce::var v) { onUi (v); }))
{
    addAndMakeVisible (web);
    setResizable (true, true);
    setResizeLimits (baseW / 2, baseH / 2, baseW * 3 / 2, baseH * 3 / 2);
    if (auto* c = getConstrainer()) c->setFixedAspectRatio ((double) baseW / (double) baseH);
    setSize (baseW, baseH);
    web.goToURL (juce::WebBrowserComponent::getResourceProviderRoot());
    startTimerHz (30);
}

WebEditor::~WebEditor()
{
    stopTimer();
}

void WebEditor::timerCallback()
{
    if (ready) web.emitEventIfBrowserIsVisible ("tick", bridge.makeTick());
}

void WebEditor::onUi (const juce::var& msg)
{
    const auto t = msg.getProperty ("t", "").toString();
    if (t == "ready")
    {
        ready = true;
        web.emitEventIfBrowserIsVisible ("init", bridge.makeInit());
        return;
    }
    if (t == "loadIR")
    {
        chooser = std::make_unique<juce::FileChooser> ("Choose an impulse response",
                                                       juce::File::getSpecialLocation (juce::File::userHomeDirectory), "*.wav;*.aif;*.aiff");
        juce::Component::SafePointer<WebEditor> safe (this);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                              [safe] (const juce::FileChooser& fc)
                              {
                                  if (safe == nullptr) return;
                                  const auto f = fc.getResult();
                                  if (f.existsAsFile()) safe->proc.loadUserIR (f);
                              });
        return;
    }
    bridge.handle (msg);
}

static const char* mimeFor (const juce::String& name)
{
    const auto ext = name.fromLastOccurrenceOf (".", false, false).toLowerCase();
    if (ext == "html") return "text/html";
    if (ext == "js")   return "text/javascript";
    if (ext == "css")  return "text/css";
    if (ext == "webp") return "image/webp";
    if (ext == "png")  return "image/png";
    if (ext == "ttf")  return "font/ttf";
    return "application/octet-stream";
}

std::optional<juce::WebBrowserComponent::Resource> WebEditor::getResource (const juce::String& url)
{
    auto name = url.fromFirstOccurrenceOf ("/", false, false).upToFirstOccurrenceOf ("?", false, false);
    if (! url.startsWith ("/")) name = url.upToFirstOccurrenceOf ("?", false, false);
    if (name.isEmpty()) name = "index.html";

    for (int i = 0; i < BinaryData::namedResourceListSize; ++i)
        if (name == BinaryData::originalFilenames[i])
        {
            int size = 0;
            if (auto* data = BinaryData::getNamedResource (BinaryData::namedResourceList[i], size))
            {
                juce::WebBrowserComponent::Resource r;
                r.data.resize ((size_t) size);
                std::memcpy (r.data.data(), data, (size_t) size);
                r.mimeType = mimeFor (name);
                return r;
            }
        }
    return std::nullopt;
}
