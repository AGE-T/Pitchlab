// ---------------------------------------------------------------------------
// PITCHLAB R42 -- the FACTORY PRESET PACK GENERATOR (the "nagyobb preset
// pack" request: "ezeket ossze kellene rakni egy nagyobb preset packbol")
// ============================================================================
// Writes the 24 hand-tuned factory programs as VST3 preset files (.vstpreset
// -- the SDK's documented format, vstpresetfile.h: the 'VST3' header + the
// ASCII class id + the chunk list, carrying our exact 'OVR1' v7 state blob
// as BOTH the component and the controller chunk -- the single-component
// law: the processor serves both interfaces with the same blob).
//
// The pack: the 13 chord presets as full instruments (each with its musical
// pitch/mix/width/low-end voicing), Random Cloud (mode 14 + seed 1977), 4
// combination programs (Deep Powerchord, Wide Cathedrals, Subharmonic Bass
// Stack, Bell Shimmer), and -- R43 -- 6 dynamic-layer programs (Risset
// Rise, Falling Cathedral, Ever-Rising Cloud, Drifting Cluster, Panoramic
// Wall, Sheppard Bells: the Shepard glide / the seeded drift / the pan
// spread as shipped, ready-made textures).
//
// Usage: octavox_preset_pack <output-dir>
//   writes <output-dir>/*.vstpreset (24 files)
// ---------------------------------------------------------------------------
#include "octavox_params.h"
#include "octavox_ids.h"

#include "pluginterfaces/base/funknown.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace octavox::vst3wrap;

namespace {

//--------------------------------------------------------------------------
// one factory program: a name + a surface edit (applied over defaultSurface)
//--------------------------------------------------------------------------
struct PresetDef {
    const char* name;
    void (*edit)(Surface& s);
};

void editPowerchordWall(Surface& s) {
    s.chordMode = 1.0; s.wetDry = 0.90; s.feedback = 0.0; s.stereoWidth = 1.0;
}
void editCathedrals(Surface& s) {
    s.chordMode = 2.0; s.pitchSemi = -12.0; s.wetDry = 0.85;
    s.feedback = 0.20; s.stereoWidth = 0.90;
}
void editSuspended(Surface& s) {
    s.chordMode = 3.0; s.wetDry = 0.90; s.stereoWidth = 1.0;
}
void editMaj9(Surface& s) {
    s.chordMode = 4.0; s.wetDry = 0.85; s.stereoWidth = 0.95;
}
void editQuartal(Surface& s) {
    s.chordMode = 5.0; s.wetDry = 0.85; s.stereoWidth = 0.95;
}
void editPolychord(Surface& s) {
    s.chordMode = 6.0; s.wetDry = 0.85; s.stereoWidth = 1.0;
}
void editAltered(Surface& s) {
    s.chordMode = 7.0; s.wetDry = 0.80; s.stereoWidth = 0.95;
}
void editCluster(Surface& s) {
    s.chordMode = 8.0; s.wetDry = 0.75; s.feedback = 0.10;
}
void editHarmonicSeries(Surface& s) {
    s.chordMode = 9.0; s.wetDry = 0.85; s.stereoWidth = 1.0;
}
void editSubharmonic(Surface& s) {
    s.chordMode = 10.0; s.pitchSemi = -12.0; s.wetDry = 0.90;
}
void editBellCloud(Surface& s) {
    s.chordMode = 11.0; s.pitchSemi = 12.0; s.wetDry = 0.80;
    s.feedback = 0.30;
}
void editChordCloud(Surface& s) {
    s.chordMode = 12.0; s.wetDry = 0.85; s.stereoWidth = 1.0;
}
void editNaturalHarmonic(Surface& s) {
    s.chordMode = 13.0; s.wetDry = 0.90;
}
void editRandomCloud(Surface& s) {
    s.chordMode = 14.0; s.chordSeed = 1977.0; s.wetDry = 0.85;
}
void editDeepPowerchord(Surface& s) {
    // the wall + the R35 sub underneath: the deep-stack combination
    s.chordMode = 1.0; s.wetDry = 0.90;
    s.subEnable = 1.0; s.subLevelDb = 6.0; s.subOctaves = 1.0;
    s.lowDuck = 0.30;
}
void editWideCathedrals(Surface& s) {
    // the organ stack, widened + breathing
    s.chordMode = 2.0; s.pitchSemi = -12.0; s.wetDry = 0.85;
    s.stereoWidth = 0.70; s.feedback = 0.30;
}
void editSubharmonicBassStack(Surface& s) {
    // the subharmonic series + the sub octave + the deep harmonics:
    // the maximum-depth configuration (the R41 doctrine: nothing above E3)
    s.chordMode = 10.0; s.pitchSemi = -12.0; s.wetDry = 0.95;
    s.subEnable = 1.0; s.subLevelDb = 3.0; s.subOctaves = 2.0;
    s.harmEnable = 1.0; s.harmLevelDb = 0.0; s.harmShape = 0.0;
}
void editBellShimmer(Surface& s) {
    // the bell partials, a seventh up, shimmering
    s.chordMode = 11.0; s.pitchSemi = 7.0; s.wetDry = 0.80;
    s.feedback = 0.35; s.stereoWidth = 0.85;
}
// -- R43: the dynamic-layer programs (the Shepard glide / the seeded
//    drift / the pan spread as shipped textures) -----------------------
void editRissetRise(Surface& s) {
    // the octave-spaced wall gliding up forever (the classic illusion:
    // the Powerchord Wall is octave-spaced -- the true Risset lattice)
    s.chordMode = 1.0; s.chordMotion = 0.35; s.wetDry = 0.90;
}
void editFallingCathedral(Surface& s) {
    // the organ stack sinking through the window, one octave below
    s.chordMode = 2.0; s.chordMotion = -0.30; s.pitchSemi = -12.0;
    s.wetDry = 0.85; s.feedback = 0.20;
}
void editEverRisingCloud(Surface& s) {
    // the diatonic field on the move, breathing (motion + drift together)
    s.chordMode = 12.0; s.chordMotion = 0.28; s.chordDrift = 0.35;
    s.chordSeed = 4242.0; s.wetDry = 0.85;
}
void editDriftingCluster(Surface& s) {
    // the chromatic cluster slowly falling out of tune with itself
    s.chordMode = 8.0; s.chordDrift = 0.60; s.chordSeed = 77.0;
    s.wetDry = 0.75; s.feedback = 0.10;
}
void editPanoramicWall(Surface& s) {
    // the wall spread edge-to-edge across the stereo field
    s.chordMode = 1.0; s.chordPan = 1.0; s.wetDry = 0.90;
}
void editShepardBells(Surface& s) {
    // the bell partials rising + the seeded wander + a touch of field
    s.chordMode = 11.0; s.chordMotion = 0.22; s.chordDrift = 0.25;
    s.chordSeed = 991.0; s.chordPan = 0.6; s.pitchSemi = 7.0;
    s.wetDry = 0.80; s.feedback = 0.30;
}
// -- R44: the CHOIR VOICING programs (the sectional doubling with the
//    singer time/pan offsets as shipped textures -- the register window,
//    the stage picture, the sections' lateness) ------------------------
void editSundayChoir(Surface& s) {
    // the full warm choir: the Maj9 voicing, every section doubled, a
    // touch of stage and breath (the round's own sound)
    s.chordMode = 4.0; s.chordPan = 0.65; s.chordDrift = 0.18;
    s.wetDry = 0.85; s.stereoWidth = 1.0;
}
void editChamberChoir(Surface& s) {
    // the small ensemble: the sus4 choir, intimate, the singers close
    // together in time and space
    s.chordMode = 3.0; s.chordPan = 0.40; s.wetDry = 0.75;
    s.feedback = 0.08;
}
void editAntiphonalChoir(Surface& s) {
    // the two halves of the choir answering each other from the stage's
    // opposite sides (the polychord's bitonal sections, spread wide)
    s.chordMode = 6.0; s.chordPan = 1.0; s.wetDry = 0.85;
}
void editCathedralChoir(Surface& s) {
    // the full organ-choir in the nave: the Cathedrals voicing, wide,
    // slowly breathing, a hint of the building's feedback tail
    s.chordMode = 2.0; s.chordPan = 0.85; s.chordDrift = 0.25;
    s.wetDry = 0.85; s.feedback = 0.22; s.stereoWidth = 1.0;
}

const PresetDef kPresets[] = {
    {"Powerchord Wall", editPowerchordWall},
    {"Cathedrals", editCathedrals},
    {"Suspended", editSuspended},
    {"Maj9", editMaj9},
    {"Quartal Stack", editQuartal},
    {"Polychord", editPolychord},
    {"Altered", editAltered},
    {"Cluster", editCluster},
    {"Harmonic Series", editHarmonicSeries},
    {"Subharmonic", editSubharmonic},
    {"Bell Cloud", editBellCloud},
    {"Chord Cloud", editChordCloud},
    {"Natural Harmonic", editNaturalHarmonic},
    {"Random Cloud", editRandomCloud},
    {"Deep Powerchord", editDeepPowerchord},
    {"Wide Cathedrals", editWideCathedrals},
    {"Subharmonic Bass Stack", editSubharmonicBassStack},
    {"Bell Shimmer", editBellShimmer},
    // R43: the dynamic-layer programs
    {"Risset Rise", editRissetRise},
    {"Falling Cathedral", editFallingCathedral},
    {"Ever-Rising Cloud", editEverRisingCloud},
    {"Drifting Cluster", editDriftingCluster},
    {"Panoramic Wall", editPanoramicWall},
    {"Shepard Bells", editShepardBells},
    // R44: the choir programs
    {"Sunday Choir", editSundayChoir},
    {"Chamber Choir", editChamberChoir},
    {"Antiphonal Choir", editAntiphonalChoir},
    {"Cathedral Choir", editCathedralChoir},
};
constexpr int kPresetCount =
    static_cast<int>(sizeof(kPresets) / sizeof(kPresets[0]));

//--------------------------------------------------------------------------
// the .vstpreset writer (the format: vstpresetfile.h's documented layout)
//--------------------------------------------------------------------------
void put32(std::vector<char>& b, uint32_t v) {
    for (int i = 0; i < 4; ++i) b.push_back((char)((v >> (8 * i)) & 0xFF));
}
void put64(std::vector<char>& b, uint64_t v) {
    for (int i = 0; i < 8; ++i) b.push_back((char)((v >> (8 * i)) & 0xFF));
}
void putId(std::vector<char>& b, const char id[4]) {
    b.push_back(id[0]); b.push_back(id[1]); b.push_back(id[2]); b.push_back(id[3]);
}
void putStr(std::vector<char>& b, const std::string& s) {
    b.insert(b.end(), s.begin(), s.end());
}

// The component/controller state blob: our 'OVR1' v7 blob (writeStateData
// into a memory buffer -- a minimal IBStream adapter).
struct MemStream : Steinberg::IBStream {
    std::vector<char> data;
    Steinberg::uint32 refs = 1;
    Steinberg::tresult PLUGIN_API read(void* buffer, Steinberg::int32 numBytes,
                                       Steinberg::int32* numBytesRead) override {
        (void)buffer; (void)numBytes; (void)numBytesRead; return Steinberg::kNotImplemented;
    }
    Steinberg::tresult PLUGIN_API write(void* buffer, Steinberg::int32 numBytes,
                                        Steinberg::int32* numBytesWritten) override {
        const char* p = static_cast<const char*>(buffer);
        data.insert(data.end(), p, p + numBytes);
        if (numBytesWritten) *numBytesWritten = numBytes;
        return Steinberg::kResultOk;
    }
    Steinberg::tresult PLUGIN_API seek(Steinberg::int64, Steinberg::int32,
                                       Steinberg::int64*) override {
        return Steinberg::kNotImplemented;
    }
    Steinberg::tresult PLUGIN_API tell(Steinberg::int64*) override {
        return Steinberg::kNotImplemented;
    }
    Steinberg::tresult PLUGIN_API queryInterface(const Steinberg::TUID, void**) override {
        return Steinberg::kNotImplemented;
    }
    Steinberg::uint32 PLUGIN_API addRef() override { return ++refs; }
    Steinberg::uint32 PLUGIN_API release() override { return --refs; }
};

bool writePresetFile(const std::string& path, const PresetDef& def) {
    // (1) the state blob (the component = the controller chunk: the
    // single-component law)
    MemStream ms;
    StateData st;
    st.cfg = defaultConfig();
    st.cfg.sample_rate = 48000.0;
    st.channels = 2;
    st.surface = defaultSurface();
    def.edit(st.surface);
    if (!writeStateData(&ms, st)) {
        std::fprintf(stderr, "writeStateData failed for %s\n", def.name);
        return false;
    }
    const std::vector<char>& blob = ms.data;

    // (2) the meta XML (the host's preset browser fields)
    std::string xml = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";
    xml += "<PluginFields>\n";
    xml += "  <PluginField name=\"Name\" value=\"" + std::string(def.name) + "\"/>\n";
    xml += "  <PluginField name=\"Vendor\" value=\"PitchLab Project\"/>\n";
    xml += "</PluginFields>\n";

    // (3) assemble: header (48 B) + Comp + Cont + Info + the chunk list
    std::vector<char> f;
    putId(f, "VST3");
    put32(f, 1);  // the format version
    // the ASCII-encoded class id (32 chars): this build's processor FUID
    char cid[40];
    Steinberg::FUID fuid(build::OctavoxNativeProcessorUID);
    fuid.toString(cid);
    char ascii[36] = {0};
    {
        // strip the braces: "{873F1EDC-CA01-...}" -> "873F1EDCCA01..." (32)
        int w = 0;
        for (const char* p = cid; *p && w < 32; ++p)
            if (*p != '{' && *p != '}' && *p != '-') ascii[w++] = *p;
        ascii[w] = 0;
    }
    putStr(f, ascii);                       // 32 bytes
    const uint64_t listOffsetPos = f.size();
    put64(f, 0);                            // patched below
    const uint64_t compOff = f.size();
    putId(f, "Comp");
    f.insert(f.end(), blob.begin(), blob.end());
    const uint64_t contOff = f.size();
    putId(f, "Cont");
    f.insert(f.end(), blob.begin(), blob.end());
    const uint64_t infoOff = f.size();
    putId(f, "Info");
    putStr(f, xml);
    const uint64_t listOff = f.size();
    // patch the list offset
    {
        uint64_t v = listOff;
        for (int i = 0; i < 8; ++i)
            f[listOffsetPos + i] = (char)((v >> (8 * i)) & 0xFF);
    }
    putId(f, "List");
    put32(f, 3);  // three chunks
    putId(f, "Comp"); put64(f, compOff); put64(f, (uint64_t)blob.size() + 4);
    putId(f, "Cont"); put64(f, contOff); put64(f, (uint64_t)blob.size() + 4);
    putId(f, "Info"); put64(f, infoOff); put64(f, (uint64_t)xml.size() + 4);

    FILE* out = std::fopen(path.c_str(), "wb");
    if (!out) {
        std::fprintf(stderr, "cannot write %s\n", path.c_str());
        return false;
    }
    const size_t wrote = std::fwrite(f.data(), 1, f.size(), out);
    std::fclose(out);
    return wrote == f.size();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: %s <output-dir>\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];
    // the file-name prefix follows the ROUND-TAGGED identity (the single
    // authority: octavox_build_config.h -- the same name the host shows)
    const std::string prefix = std::string(build::kPluginDisplayName) + " - ";
    int ok = 0;
    for (int i = 0; i < kPresetCount; ++i) {
        const std::string path = dir + "/" + prefix + kPresets[i].name + ".vstpreset";
        if (writePresetFile(path, kPresets[i])) {
            std::printf("wrote %s\n", path.c_str());
            ++ok;
        }
    }
    std::printf("%d / %d presets written\n", ok, kPresetCount);
    return ok == kPresetCount ? 0 : 1;
}
