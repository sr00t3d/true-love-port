#!/usr/bin/env python3
"""Check Phase F: resource catalog and loaders.

Cases:
  synthetic_mrs   TEST.MRS 4x2 (dims/colors/transparent) and FX.MRS
                  (FX footer count=1) via the --resource CLI
  synthetic_av    TEST.MID, SE_999.WAV and NAME_T.DAT (nametable)
  errors          missing and corrupt/truncated members produce an
                  explicit error, no crash (exit != 0, message on stderr)
  cache           temporary C++ driver: hit/miss, ownership
                  (shared_ptr survives invalidation), invalidate
  real_corpus     all real MRS/MIDI/WAV resolve via the --resource
                  CLI when the archives are in the lab
  base_scene      DATE/MAYUMI.DAT base scene: every referenced resource
                  (MG080, DG010M, DG010AA, DG120, N_WIN, M004, M014)
                  resolves to bytes+metadata; the NAME_L page requested
                  by LOAD_PAGE in TITLE also resolves

Usage: python3 tools/make_resource_fixtures.py
     cmake --build build -j2
     python3 tools/test_resource_service.py
"""
import os
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
LAB = os.path.join(ROOT, "..")
BIN = os.path.join(ROOT, "build", "truelove_dat_inspect")
FIXTURE = os.path.join(ROOT, "tests", "resource_archive")


def run(args, timeout=120):
    p = subprocess.run(args, capture_output=True, text=True, timeout=timeout)
    return p.returncode, p.stdout + p.stderr


def resource(archive, name):
    return run([BIN, archive, "--resource", name])


def main():
    results = []

    def check(label, ok, detail=""):
        results.append(ok)
        print(("PASS " if ok else "FAIL ") + label +
              ((" — " + detail) if detail and not ok else ""))

    rc, out = resource(FIXTURE, "TEST.MRS")
    check("synthetic_mrs", rc == 0 and "width=4 height=2" in out and
          "colors=4" in out and "transparent=2" in out and
          "fx_records=0" in out, out.strip())
    rc, out = resource(FIXTURE, "FX.MRS")
    check("synthetic_fx", rc == 0 and "width=16 height=16" in out and
          "fx_records=1" in out, out.strip())
    rc, out = resource(FIXTURE, "TEST.MID")
    check("synthetic_midi", rc == 0 and "format=0 tracks=1" in out, out.strip())
    rc, out = resource(FIXTURE, "SE_999.WAV")
    check("synthetic_wav", rc == 0 and "sample_rate=22050" in out and
          "bits=16" in out, out.strip())
    rc, out = resource(FIXTURE, "NAME_T.DAT")
    check("synthetic_page", rc == 0 and "nametable=1 labels=3" in out,
          out.strip())

    errors_ok = True
    for name in ("NAO_EXISTE.MRS", "TRUNC.MRS", "BADBYTE.MRS",
                 "BADDIM.MRS", "BAD.MID", "BAD.WAV"):
        rc, out = resource(FIXTURE, name)
        if rc == 0 or not out.strip():
            errors_ok = False
            print("  expected error did not come:", name, rc, out.strip())
    check("errors", errors_ok)

    # Cache/ownership via a temporary C++ driver linked to the real service.
    driver = r'''
#include "resource_service.hpp"
#include <iostream>
int main(int argc, char** argv) {
    ResourceService svc({argv[1], argv[1], argv[1], argv[1]});
    auto a = svc.loadMrs("TEST");
    auto b = svc.loadMrs("test.mrs");
    if (!a.ok() || !b.ok()) { std::cerr << "load failed\n"; return 1; }
    if (a.value->get() != b.value->get()) { std::cerr << "cache did not reuse\n"; return 1; }
    if (svc.cacheHits() != 1 || svc.cacheMisses() != 1) { std::cerr << "stats\n"; return 1; }
    if ((*a.value)->width != 4 || (*a.value)->palette[0][3] != 0) {
        std::cerr << "metadata/palette\n"; return 1;
    }
    svc.invalidate(ResourceKind::Mrs, "TEST.MRS");
    if (svc.cacheSize() != 0) { std::cerr << "invalidate\n"; return 1; }
    if ((*a.value)->height != 2) { std::cerr << "ownership\n"; return 1; }
    auto c = svc.loadMrs("TEST.MRS");
    if (!c.ok() || c.value->get() == a.value->get()) {
        std::cerr << "reload after invalidate\n"; return 1;
    }
    auto missing = svc.loadMidi("NAO_EXISTE");
    if (missing.ok() || missing.error->kind != ResourceErrorKind::NotFound) {
        std::cerr << "typed notfound\n"; return 1;
    }
    auto corrupt = svc.loadMrs("BADBYTE.MRS");
    if (corrupt.ok() || corrupt.error->kind != ResourceErrorKind::Corrupt) {
        std::cerr << "typed corrupt\n"; return 1;
    }
    auto catalog = svc.catalog();
    if (!catalog.ok() || catalog.value->size() != 40) {
        std::cerr << "synthetic catalog\n"; return 1;
    }
    std::cout << "cache-ok\n";
    return 0;
}
'''
    with tempfile.TemporaryDirectory() as td:
        src = os.path.join(td, "driver.cpp")
        exe = os.path.join(td, "driver")
        with open(src, "w") as f:
            f.write(driver)
        rc, out = run(["g++", "-std=c++17", "-Wall", "-Wextra",
                       "-I", os.path.join(ROOT, "src"), src,
                       os.path.join(ROOT, "src", "resource_service.cpp"),
                       os.path.join(ROOT, "src", "dat_reader.cpp"),
                       "-o", exe])
        if rc == 0:
            rc, out = run([exe, FIXTURE])
        check("cache", rc == 0 and "cache-ok" in out, out.strip())

    # Real corpus, when the archives are present in the lab. One C++
    # driver loads everything in a single process (the per-resource CLI
    # would re-read the archive on every invocation).
    real = {fn: os.path.join(LAB, fn) for fn in ("MRS", "MIDI", "EFF", "DATE")}
    if all(os.path.exists(p) for p in real.values()):
        driver2 = r"""
#include "resource_service.hpp"
#include <iostream>
int main(int argc, char** argv) {
    ResourceService svc({argv[1], argv[2], argv[3], argv[4]});
    auto catalog = svc.catalog();
    if (!catalog.ok()) { std::cerr << catalog.error->message << "\n"; return 1; }
    int mrs = 0, midi = 0, wav = 0, page = 0, bad = 0;
    for (const auto& e : *catalog.value) {
        bool ok = false;
        switch (e.kind) {
            case ResourceKind::Mrs: ok = svc.loadMrs(e.name).ok(); ++mrs; break;
            case ResourceKind::Midi: ok = svc.loadMidi(e.name).ok(); ++midi; break;
            case ResourceKind::Wav: ok = svc.loadWav(e.name).ok(); ++wav; break;
            case ResourceKind::Page: ok = svc.loadPage(e.name).ok(); ++page; break;
        }
        if (!ok) { ++bad; std::cerr << "failed: " << e.name << "\n"; }
    }
    std::cout << "mrs=" << mrs << " midi=" << midi << " wav=" << wav
              << " page=" << page << " bad=" << bad << "\n";
    return bad == 0 && mrs == 299 && midi == 16 && wav == 16 && page == 118
        ? 0 : 1;
}
"""
        with tempfile.TemporaryDirectory() as td:
            src = os.path.join(td, "driver2.cpp")
            exe = os.path.join(td, "driver2")
            with open(src, "w") as f:
                f.write(driver2)
            rc, out = run(["g++", "-std=c++17", "-Wall", "-Wextra",
                           "-I", os.path.join(ROOT, "src"), src,
                           os.path.join(ROOT, "src", "resource_service.cpp"),
                           os.path.join(ROOT, "src", "dat_reader.cpp"),
                           "-o", exe])
            if rc == 0:
                rc, out = run([exe, real["MRS"], real["MIDI"],
                               real["EFF"], real["DATE"]])
            check("real_corpus", rc == 0 and "bad=0" in out, out.strip())

        cena = [("MRS", "MG080.MRS"), ("MRS", "DG010M.MRS"),
                ("MRS", "DG010AA.MRS"), ("MRS", "DG120.MRS"),
                ("MRS", "N_WIN.MRS"), ("MIDI", "M004.MID"),
                ("MIDI", "M014.MID"), ("DATE", "NAME_L.DAT")]
        cena_ok = True
        for archive, name in cena:
            rc, out = resource(real[archive], name)
            if rc != 0:
                cena_ok = False
                print("  base_scene failed:", archive, name, out.strip())
        check("base_scene", cena_ok)
    else:
        print("SKIP real_corpus/base_scene (archives missing in the lab)")

    print(f"{sum(results)}/{len(results)} PASS")
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
