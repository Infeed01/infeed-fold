#include "../Source/PluginProcessor.h"
#include <juce_audio_formats/juce_audio_formats.h>
#include <cstdio>
// render offline di un kick finto con varie impostazioni
static void setP(FoldProcessor& p,const char* id,float v){ auto* par=p.apvts.getParameter(id); par->setValueNotifyingHost(par->convertTo0to1(v)); }
int main(){
  juce::ScopedJuceInitialiser_GUI init;
  const double sr=44100; const int N=44100, B=512;
  std::vector<float> kick(N);
  for(int i=0;i<N;i++){ double t=i/sr; double f=45+150*std::exp(-t*30); static double ph=0; ph+=2*M_PI*f/sr; kick[i]=(float)(0.9*std::sin(ph)*std::exp(-t*4)); }
  auto run=[&](const char* name,std::function<void(FoldProcessor&)> cfg, std::vector<float>* outv=nullptr){
    FoldProcessor p; cfg(p); p.prepareToPlay(sr,B);
    juce::AudioBuffer<float> buf(2,B); juce::MidiBuffer m; std::vector<float> o(N);
    double peak=0; bool bad=false;
    for(int s=0;s<N;s+=B){ int n=std::min(B,N-s); buf.setSize(2,n,false,false,true);
      for(int c=0;c<2;c++) for(int i=0;i<n;i++) buf.setSample(c,i,kick[s+i]);
      p.processBlock(buf,m);
      for(int i=0;i<n;i++){ float y=buf.getSample(0,i); if(!std::isfinite(y)) bad=true; o[s+i]=y; peak=std::max(peak,(double)std::abs(y)); } }
    printf("%-22s latency=%d peak=%.3f %s\n",name,p.getLatencySamples(),peak,bad?"NaN!":"ok");
    if(outv) *outv=o;
    // wav
    juce::File f(juce::String("/tmp/fold_")+name+".wav"); f.deleteFile();
    juce::WavAudioFormat wf; std::unique_ptr<juce::OutputStream> os(f.createOutputStream().release());
    std::unique_ptr<juce::AudioFormatWriter> w(wf.createWriterFor(os.release(),sr,1,24,{},0));
    juce::AudioBuffer<float> ob(1,N); ob.copyFrom(0,0,o.data(),N); w->writeFromAudioSampleBuffer(ob,0,N);
    return p.getLatencySamples();
  };
  const char* shapes[]={"sine","tri","laser","tanh","hard"};
  for(int s=0;s<5;s++){ std::string nm=std::string("shape_")+shapes[s]; run(nm.c_str(),[&](FoldProcessor& p){ setP(p,"shape",(float)s); setP(p,"drive",18); setP(p,"out",0);}); }
  // mix 0 = segnale pulito ritardato della latenza
  std::vector<float> o; int L=run("mix0_check",[&](FoldProcessor& p){ setP(p,"mix",0); setP(p,"out",0); },&o);
  double err=0; for(int i=L;i<N;i++) err=std::max(err,(double)std::abs(o[i]-kick[i-L])); printf("  mix0 max err vs input delayed: %.6f\n",err);
  run("sub120_mix0",[&](FoldProcessor& p){ setP(p,"mix",0); setP(p,"out",0); setP(p,"sub",120);},&o);
  run("sub120_laser",[&](FoldProcessor& p){ setP(p,"sub",120); setP(p,"drive",24); setP(p,"out",0);});
  run("os8_bias",[&](FoldProcessor& p){ setP(p,"os",3); setP(p,"bias",0.4f); setP(p,"drive",30); setP(p,"out",0); setP(p,"tone",6000); setP(p,"clip",1);});
  run("os1",[&](FoldProcessor& p){ setP(p,"os",0); setP(p,"out",0);});
  return 0;
}
