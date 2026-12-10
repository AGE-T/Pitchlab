# PITCHLAB R52 — THE BANK KERNEL: THE SEAM + THE POOL (Findings)

**A round tárgya:** az R51 tanulmány elfogadott §11-es tervének első
implementációs fordulója — a collector-vonal (`audit-fixes-world-
signalsmith-pixel-ui` @ `002f8ed1`) hangmotorjainak egyesítése a
kórusvonal fagyott magja mellé **additív wet bankokként**, a folyamat-szintű
worker-pool kernellel és a két-sávos determinizmus törvényével.
A round a "mehet az r52" szóra nyílt.

---

## 1. Amit a round leszállított

| Darab | Tartalom |
|---|---|
| **exteng/** | A collector 8 forrásfájljának verbatim kivonata (core: types/errors/pitch_engine/engine_registry/resampler + vardelay_engine + az umbrella). Az EGY dokumentált eltérés: az `engine_registry.cpp` regisztrációs pontja az exteng-részhalamzra szűkült. A `pitchlab` névtér megtartva; a verbatim-move fegyelem (R51 §11) teljesül. |
| **src/voice_bank_host.{h,cpp}** | A KERNEL: `BankPool` (a WORLD pool törvényei általánosítva: folyamatszintű `clamp(cores−2,1,8)`, epoch-wake audio út, attach/detach életciklus), `VardelayBankHost` (wet-grid job modell: 2 s szegmensek, 2 slot/példány, példányonkénti grid-stagger, maszkolt pow2 fix-elrendezésű gyűrűk publikált atomi frontokkal, a collector readWet seam-blend törvénye, a pacing törvény, a worker-oldali job-újrahasznosítás + AZ ASZINKRON BANKAKTIVÁLÁS, a két-sávos determinizmus törvénye, a glide curve-gyűrű a MEGOSZTOTT `Config::kGlideMult`-tal). |
| **A varrat a magban** | `MultichannelShifter::setBankWet()` — a branch-védett additív wet-injekció a hangonkénti motorok UTÁN, a low-end/width láncvég ELŐTT (16.14.0 → 16.15.0). Bit-semleges konstrukcióval: a pointerek nullptr-ek az alapértelmezett felületen. |
| **A paraméterfelület EGYSZERRE** | ids 67..79 (master + 4 bank × [enable, engine, mix]), blob v11 (a v1..v10 restore lánc megtartva), 80 paraméter, verzió 1.13.0, R52 round-tag, mind a 9 változat FUID-ja R52-re verve. |
| **A processzor bekötése** | `banksSync` (aszinkron aktiválási kérések, az align-all emissziós L = max(core, legmélyebb aktív bank), a 10 ms-os mix-gate slew), `banksProcessChunk` (fix sorrend: bank index szerint emelkedő), a hangfelület bank-tükre a `applyChordToEngine`-ben és `banksPushManual`-ban, a **két sáv** a host `processMode`-jából (per-blokk + setup). |
| **A paced kapacitási mátrix** | `cli/r52_capacity.cpp` — az admission törvény műszere (§11.3/§11.4): instance × blokk × ráta mátrix fallal-clock paced meghajtással, teljes-CPU RTF-méréssel és a zero-fallback admission gate-tel. |
| **A coexistence probe** | `octavox-work/r52/probe/r52_coexistence.cpp` — a korona: a VALÓDI R49+R52 bundle-ök egy folyamatban. |

## 2. A round során megtalált és javított kernelhibák

A part 1 (WIP @ 067efe22) után a tesztek három valós hibát tártak fel —
mindhármat a roundon belül javítottuk, mindegyik a determinizmus vagy az
éhenhalás törvényét érintette:

1. **A késleltetés-tudatos haláltörvény.** A collector eredeti feltétele
   (`e0 ≥ span + wetLen`) a késleltetetlen emissziós pozícióra nézett — de
   ennek a kernelnek a mixje a **késleltetett** `c = e0 − delaySamples`
   pozíciókon olvas (a kórus base-delay domain, max `kDelayMargin`). Egy
   jobot a saját spanja végének elérésekor megölve a mix még élő seam-olvasása
   előd nélkül maradt: a readWet dry-t adott, az offline várakozás pedig a
   halott elődre várt a deadline-ig. **Javítás:** a halál `e0 − kDelayMargin`
   küszöbre tolása (a legutolsó lehetséges késleltetett olvasás után).

2. **A pozíciónkénti readiness (a per-voice max hibája).** Az offline várakozás
   eredeti `allReady`-je hangonként a slotok **maximum** wetPub-ját hasonlította
   — job-cserénél a maximum a visszavonuló jobé volt, miközben a mix az ÚJ
   jobot olvassa: versenyfüggő dry az offline sávon belül, törve a §11.4
   bit-exact szerződést. **Javítás:** a `readyForMix()` — a readWet pontos
   tükre pozíciónként, a mix ablakának minden span-határpontját probálva
   (span eleje / seam eleje / span vége), plusz az **elérhetőségi törvény**
   (`c ≥ streamPos − W`: a blokk pacing-határán túl pozíció ebben a blokkban
   sosem áll elő — determinisztikus dry, nem várakozás).

3. **A determinisztikus aktiválási kapu.** Az aszinkron aktiválás eredetileg
   a worker prepare-készültségének pillanatára nyitotta a wet-et — a wet
   kezdete a worker időzítésétől függött (két friss session nem volt
   bit-exact). **Javítás (a törvény):** a bank órája a **REQUEST blokkjától**
   indul (a process hívások a kérés után mind futnak, aktivált állapottól
   függetlenül — a processzor `banksProcessChunk`-ja hívja a bankot a request
   blokkjától kezdve); a wet-rács egy **fix kapunál** nyílik
   (`kActivationGateSeconds` = 0,5 s — a mért ~46 ms prepare falidő >10-szerese);
   az offline sáv a blokk elején **megvárja a prepare publikálását** (a ring
   első írt pozíciója így a bank-óra 0-ja — determinisztikus). Lassú gépen
   (a prepare a kapun túl készülne) a realtime sáv counted-fallback-t ad — a
   determinizmus ígérete csak az offline sávra vonatkozik (a §11.4 törvénye).

**Egy processzor-oldali javítás:** a `banksProcessChunk` az `activationDone`
szűrője alatt a request blokkjait kihagyta volna a bank órájából — a hívás
most a requesttől fut (a nem preparált bank process-e csak az órát lépteti,
allokációmentesen; az offline sávon az aktiválási vár itt fut).

## 3. Az evidencia (helyi, 2 mag / 1 pool thread osztály)

| Kapu | Eredmény |
|---|---|
| `octavox_tests` | **177/177 ZÖLD** (a mag érintetlen — minden referencia-hash áll) |
| VST3 wrapper tesztek | **40/40 ZÖLD** — a 4 új R52 bank-törvény: `bank_default_neutral_BITEXACT`, `bank_offline_wet_apply_law` (wet él + friss pár bit-exact + mix-0 kapu), `bank_no_alloc_audio_path` (0 allokáció 100 bank-aktív blokk alatt — a thread-local arm törvénye), `bank_realtime_lane_drive` (200 blokk 82 ms alatt — a sáv sosem vár) |
| Modul-integráció | **19/19 ZÖLD** (a 67→80 legacy-roll a modul-harnessban) |
| **R52 coexistence probe** | **MINDEN TÖRVÉNY ZÖLD** — side-by-side (FUID-ok, nevek, 1.12.0→1.13.0), append 67→80, **default lockstep 0/144000 bit-exact**, a wet él (74559/144000 diff) + determinisztikus (friss pár 0 diff), a mix-0 és master-0 kapuk bit-exact módon visszahajtanak, a v10 blob R49-ből R52-be restore-ol (bank slotok alapbeállítás, a chord felület verbatim, a restore-olt sessionek bit-exact) |
| Paced kapacitási kapu | 1-példányos RTF **0,007–0,008** (a teljes CPU/másodperc hang — a 16 példány ~0,12 RTF: még 1 pool thread is tartja); a paced 16-példányos steady mérés 368 dry voice-frame / 4,2 M (0,009%) — a 2 magos scheduler seam-tranzitja; a hard zero-fallback kapu a ≥8 hardver-threades osztályé (a tool ott verbatim kényszeríti) |
| Kapacitási mátrix (2 mag) | **128/512 blokk: 100% wet minden kardinalitásnál (1..16)**; 1024 blokk ~50–61% wet (a ritka dispatch + a 2 magos versengés határa — lásd §5) |

## 4. A kapacitási táblázat mint admission-törvény (a leszállított adat)

A `octavox_r52_capacity --matrix` kimenete a **statikus mért táblázat**
(a §10 döntés: először statikus, dinamikus capping később). A 2 magos
osztály (1 pool thread) változatlanul **100% wet-et ad 16 instance-ig** a
128/512 blokkokon 44,1/48/96 kHz-en — a vardelay E=0,10 s preset-baked
konfiguráció RTF-je (0,008/példány) miatt a §7 "per-voice" sorai ezen a
motoron még a legkisebb gépen is kényelmesen beférnek. A CI 4 vCPU-s
osztályát a `--gate-hard 2` konzervatív kapu őrzi (a 4 vCPU-s futás adata
a CI evidencia-artifactban landol), a ≥8 hardveres osztályon a tool a
§11.4 verbatim 16-instance 0-fallback kaput kényszeríti.

## 5. Nyitott kérdések (R53-ra jegyzett)

- **A 1024-es blokk osztály ~50%-a a 2 magos gépen**: a jelenség a ritka
  dispatch (21 ms) + a scheduler versengés hatása a seam-tranzitok körül;
  a 4 vCPU-s CI-adat dönti el, hogy a jelenség géposztály- vagy
  konfigurációs-e. A DAW-ban tipikus 32–512 blokkokon nem jelentkezik
  (100% wet).
- **A 0,007-es RTF vs a collector 0,48 mérése**: a collector mérése a saját,
  jóval nagyobb exkurziójú konfigurációján készült; az R52 preset-baked
  (E=0,10 s) konfiguráció a saját mérését kapta — az admission-táblázat a
  SAJÁT konfiguráció törvénye.
- **A runtime engine-paraméter inert** R53-ig (a swap-gépezet hiányzik — a
  kódban dokumentálva); a blob v11 és a FUID-felület már minden gépezetet
  kiszolgál.
- **A pool/dlclose lebontási sorrend** egy több-modulos host folyamatban:
  a probe az immediate-exit törvényt alkalmazza (a folyamatön életciklus
  törvényei a wrapper suite-éi); az R53-as szállítási kapcsoknál a host-oldali
  szabványos gyakorlatot (a proceszor release UTÁN a modul) rögzítjük.

## 6. A delivery

A delivery a `r31-telemetry-demo` vonalon fut (a workflow a branchen
triggerezik, a BUNDLE R52-re gördült, a kapacitási kapu a linux-core job
új lépése). A branch-történet: a part 1 a `r52-engine-seam-wip` oldalágon
@ 067efe22 (a /tmp-reset elleni védett állapot), a part 2 (a javítások + a
tesztek + a probe + a kapacitás + a workflow + ez a dokumentum) a delivery
commitban egyesül.
