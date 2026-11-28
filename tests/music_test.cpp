#include "AudioVisualizer.h"
#include "DemoSong.h"
#include "PhoneAudioRelay.h"
#include "PhoneMusic.h"
#include <fstream>
#include <iterator>
#include <vector>
#include <cassert>
#include <cstdio>
using namespace AudioSpectrum;
namespace {
struct Matrix {
  uint16_t pixels[32][64] = {};
  void fillScreen(uint16_t color) { for (auto& row : pixels) std::fill(row, row+64, color); }
  void drawFastHLine(int x,int y,int n,uint16_t c) {
    assert(x>=0 && y>=0 && x+n<=64 && y<32);
    std::fill(pixels[y]+x, pixels[y]+x+n, c);
  }
  void drawFastVLine(int x,int y,int n,uint16_t c) {
    assert(x>=0 && y>=0 && x<64 && y+n<=32);
    for (int i=0; i<n; ++i) pixels[y+i][x]=c;
  }
};
void testDemo() {
  std::ifstream file("media/summer-park.wav", std::ios::binary);
  assert(file);
  const std::vector<uint8_t> wav((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
  const DemoSong::Clip clip(wav.data(), wav.size());
  assert(clip.durationMs()==44000 && clip.outputFrames()==44*44100);
  assert(DemoSong::Clip(wav.data(), wav.size()-1).durationMs()==0);
  assert(clip.output(clip.outputFrames())==0 && clip.output(UINT32_MAX)==0);
  int16_t pcm[count]; uint8_t spectrum[bands]; Analyzer analyzer;
  unsigned audible=0, variation=0; uint8_t previous[bands]={};
  for (unsigned ms=0; ms<44000; ms+=71) {
    clip.windowAt(ms,pcm,count);
    analyzer.analyze(pcm,spectrum);
    const int end=int(uint64_t(ms)*DemoSong::rate/1000);
    for (unsigned i=0; i<count; ++i) {
      const int pos=end-int(count)+int(i);int sum=0;
      if (pos>=0) for (unsigned phase=0; phase<4; ++phase) sum+=clip.output(pos*4+phase);
      assert(pcm[i]==sum/4);
    }
    audible+=(*std::max_element(spectrum,spectrum+bands)>5);
    variation+=!std::equal(spectrum,spectrum+bands,previous);
    std::copy(spectrum,spectrum+bands,previous);
  }
  assert(audible>500 && variation>500);
}
void testDisplays() {
  using namespace AudioVisualizer;
  State state; Matrix matrix; uint8_t spectrum[bands]={};int16_t pcm[count]={};
  for (unsigned i=0;i<count;++i)pcm[i]=int16_t(12000*std::sin(i*.2));
  spectrum[2]=32;state.advance(spectrum, pcm);
  Mode mode=Mode::Bars;
  assert(!parse("unavailable",mode) && mode==Mode::Bars);
  for (unsigned i=0;i<4;++i)assert(parse(name(Mode(i)),mode) && mode==Mode(i));
  state.draw(matrix,Mode::Bars);
  assert(matrix.pixels[0][8] && matrix.pixels[31][10] && !matrix.pixels[31][11]);
  state.draw(matrix,Mode::Mirror);
  assert(matrix.pixels[0][8] && matrix.pixels[31][8] && matrix.pixels[15][8]!=matrix.pixels[16][8]);
  state.draw(matrix,Mode::Waterfall);
  assert(matrix.pixels[0][11]==waterfallColors[15] && !matrix.pixels[1][11]);
  assert(*std::min_element(state.trace,state.trace+64)<10 && *std::max_element(state.trace,state.trace+64)>22);
  state.draw(matrix,Mode::Scope);
  for (unsigned x=0;x<64;++x)assert(matrix.pixels[state.trace[x]][x]==rgb(115,255,186));
  spectrum[2]=0;state.advance(spectrum, nullptr);
  assert(state.levels[2]==29 && state.heat(0,2)==0 && state.heat(1,2)==15);
  for (unsigned i=0;i<32;++i)state.advance(spectrum, nullptr);
  assert(!state.heat(31,2) && !state.levels[2]);
  std::fill(pcm,pcm+count,int16_t(-3500));state.advance(spectrum,pcm);
  for(auto y:state.trace)assert(y==16);
  state.clear();assert(!state.heat(0,2));
}
}
int main() {
  // Feed each IMA block in unaligned fragments like a multipart upload. Only
  // complete, published packets belong to the consumer.
  uint32_t storage[4 * PhoneMusic::blockBytes / 4] = {};
  PhoneMusic::Stream stream;
  stream.begin(storage, 4, 4 * PhoneMusic::blockSamples + 3);
  uint8_t block[PhoneMusic::blockBytes] = {};
  block[0] = 100; block[4] = 0x91;
  auto publish = [&](uint32_t offset) {
    stream.stage(offset, 0, block, 3);
    stream.stage(offset, 3, block + 3, 19);
    stream.stage(offset, 22, block + 22, sizeof(block) - 22);
    stream.commit(1);
  };
  int16_t decoded[PhoneMusic::blockSamples];
  publish(0); assert(!stream.read(decoded, 3));
  publish(1); assert(stream.read(decoded, 3) == 3);
  assert(decoded[0] == 100 && decoded[1] == 101 && decoded[2] == 100);
  assert(stream.read(decoded, PhoneMusic::blockSamples - 3) == PhoneMusic::blockSamples - 3);
  assert(stream.read(decoded, PhoneMusic::blockSamples) == PhoneMusic::blockSamples);
  assert(stream.stalls == 1 && stream.freeBlocks() == 4 && !stream.read(decoded, 1));
  publish(2); publish(3); publish(4);
  assert(stream.read(decoded, PhoneMusic::blockSamples) == PhoneMusic::blockSamples);
  assert(stream.read(decoded, PhoneMusic::blockSamples) == PhoneMusic::blockSamples);
  assert(stream.read(decoded, PhoneMusic::blockSamples) == 3 && decoded[0] == 100);
  assert(!stream.read(decoded, 1) && stream.total == stream.played && stream.freeBlocks() == 4);
  using PhoneAudioRelay::Action;
  PhoneAudioRelay::State relay;
  const uint32_t boot = UINT32_MAX - 2000;
  assert(relay.next(boot, false, false) == Action::None);
  relay.configure(true, boot, 4000);
  assert(relay.next(boot + 3999u, false, false) == Action::None);
  assert(relay.next(boot + 4000u, false, true) == Action::None);
  assert(relay.next(boot + 4000u, false, false) == Action::Connect);
  assert(relay.next(boot + 4100u, false, false) == Action::None);
  assert(relay.next(boot + 4100u, true, false) == Action::StartLine);
  assert(relay.next(boot + 4101u, true, false) == Action::None);
  assert(relay.next(boot + 10000u, true, true) == Action::None);
  assert(relay.next(boot + 19000u, false, false) == Action::Connect);
  relay.pause();
  assert(relay.next(boot + 40000u, true, false) == Action::None);
  assert(relay.next(boot + 40000u, false, false) == Action::None);
  relay.configure(true, boot + 40000u);
  assert(relay.next(boot + 40000u, true, false) == Action::StartLine);
  relay.configure(false, boot);
  assert(relay.next(boot + 40000u, false, false) == Action::None);
  std::puts("Phone relay boot, reconnect, playback backoff, pause, resume and clock wrap passed.");
  Analyzer analyzer;
  int16_t pcm[count] = {};
  uint8_t levels[bands];
  auto silent = [&]() {
    analyzer.analyze(pcm, levels);
    for (const auto level : levels) assert(level == 0);
  };
  silent();
  std::fill(pcm, pcm+count, 2560);
  silent(); // A stable ADC bias must not light the bass bar.
  for (unsigned band=0; band<bands; ++band) {
    const unsigned bin=(edges[band]+edges[band+1]-1)/2;
    auto tone = [&](int amplitude){
      for(unsigned i=0;i<count;++i)pcm[i]=int16_t(200+amplitude*std::cos(6.283185307*bin*i/count));
      analyzer.analyze(pcm,levels);
    };
    tone(11000);
    assert(unsigned(std::max_element(levels,levels+bands)-levels)==band);
    const auto loud=levels[band];
    tone(1000); assert(loud>levels[band]+8);
  }
  std::fill(pcm,pcm+count,0);silent();
  testDemo();testDisplays();
  std::puts("Bundled 44-second demo, PCM timing, four LED renderers and retained waterfall history passed.");
  std::puts("Music spectrum: DC, silence, 16 frequency bands and level changes passed.");
}
