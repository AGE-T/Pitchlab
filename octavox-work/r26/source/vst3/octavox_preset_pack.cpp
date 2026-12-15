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
#include "octavox_presets.h"  // R45: the shared factory table (the UI's
                              // PRESET strip consumes the same rows)
#include "octavox_ids.h"

#include "pluginterfaces/base/funknown.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace octavox::vst3wrap;

namespace {

//--------------------------------------------------------------------------
// R45: one factory program = one row of the SHARED table
// (octavox_presets.h -- the single source of truth; the editor's PRESET
// strip and this pack writer can never drift apart). The edits apply over
// defaultSurface via applyFactoryPreset (the same law the old per-preset
// edit functions implemented -- the values are VERBATIM).
//--------------------------------------------------------------------------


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

bool writePresetFile(const std::string& path, const FactoryPreset& def) {
    // (1) the state blob (the component = the controller chunk: the
    // single-component law). R56: the preset applies BOTH spaces -- the
    // parameter surface AND the BANK BAG rows (applyFactoryPresetFull: the
    // curated bank recipes bake their bag edits into the v12 blob section,
    // the same rows the editor's strip would set through the vendor
    // surface; the unlisted slots keep their canonical defaults).
    MemStream ms;
    StateData st;
    st.cfg = defaultConfig();
    st.cfg.sample_rate = 48000.0;
    st.channels = 2;
    st.surface = defaultSurface();
    applyFactoryPresetFull(st.surface, st.bag, def);  // R56: both spaces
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
    for (int i = 0; i < kFactoryPresetCount; ++i) {
        const std::string path = dir + "/" + prefix + kFactoryPresets[i].name + ".vstpreset";
        if (writePresetFile(path, kFactoryPresets[i])) {
            std::printf("wrote %s\n", path.c_str());
            ++ok;
        }
    }
    std::printf("%d / %d presets written\n", ok, kFactoryPresetCount);
    return ok == kFactoryPresetCount ? 0 : 1;
}
