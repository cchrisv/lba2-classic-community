// Host-only test for the save-directory filename predicates
// (SOURCES/SAVE_NAMES.CPP). These decide what every save scan treats as a
// slot and what the startup sweeper deletes, so the dangerous case is a
// player-typed name that merely LOOKS like writer scratch: save names may
// contain dots, so substring matching would delete real saves.

#include <cstdio>
#include <cstdlib>

#include "SAVE_NAMES.H"

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
                         __LINE__, #cond);                              \
            std::abort();                                               \
        }                                                               \
    } while (0)

int main() {
    // ── Save files: end-anchored, case-insensitive ─────────────────────────
    CHECK(SaveName_IsSaveFile("twinsen.LBA"));
    CHECK(SaveName_IsSaveFile("twinsen.lba"));
    CHECK(SaveName_IsSaveFile("current.Lba"));
    CHECK(SaveName_IsSaveFile("my.save.file.LBA")); // dots are legal in names
    CHECK(!SaveName_IsSaveFile("twinsen.LBA.tmp.123.4")); // scratch, not a slot
    CHECK(!SaveName_IsSaveFile("LBA"));
    CHECK(!SaveName_IsSaveFile("notes.txt"));
    CHECK(!SaveName_IsSaveFile(""));
    CHECK(!SaveName_IsSaveFile(NULL));

    // ── Writer scratch: "<name>.LBA.tmp.<pid>.<counter>" to end of string ──
    CHECK(SaveName_IsAtomicTemp("twinsen.LBA.tmp.4242.7"));
    CHECK(SaveName_IsAtomicTemp("current.lba.tmp.1.1"));
    CHECK(SaveName_IsAtomicTemp("a.b.c.LBA.tmp.99999.12345"));

    // The blocker this predicate exists for: a real save whose player-typed
    // name contains ".LBA.tmp." must survive the sweeper.
    CHECK(!SaveName_IsAtomicTemp("notes.LBA.tmp.backup.LBA"));
    CHECK(SaveName_IsSaveFile("notes.LBA.tmp.backup.LBA")); // it IS a save

    // Near misses that must not be swept.
    CHECK(!SaveName_IsAtomicTemp("twinsen.LBA"));
    CHECK(!SaveName_IsAtomicTemp("twinsen.LBA.tmp."));         // no numbers
    CHECK(!SaveName_IsAtomicTemp("twinsen.LBA.tmp.123"));      // one field
    CHECK(!SaveName_IsAtomicTemp("twinsen.LBA.tmp.12.34.bak")); // trailing text
    CHECK(!SaveName_IsAtomicTemp("twinsen.LBA.tmp.a.b"));      // non-numeric
    CHECK(!SaveName_IsAtomicTemp("twinsen.tmp.12.34"));        // no .LBA
    CHECK(!SaveName_IsAtomicTemp(""));
    CHECK(!SaveName_IsAtomicTemp(NULL));

    std::printf("test_save_names: all checks passed\n");
    return 0;
}
