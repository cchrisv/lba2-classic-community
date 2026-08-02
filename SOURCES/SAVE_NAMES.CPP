#include "SAVE_NAMES.H"

#include <ctype.h>
#include <string.h>

static bool EndsWithNoCase(const char *name, const char *suffix) {
    const size_t n = strlen(name);
    const size_t s = strlen(suffix);
    if (s > n)
        return false;
    const char *tail = name + (n - s);
    for (size_t i = 0; i < s; i++) {
        if (tolower((unsigned char)tail[i]) != tolower((unsigned char)suffix[i]))
            return false;
    }
    return true;
}

bool SaveName_IsSaveFile(const char *name) {
    if (name == NULL)
        return false;
    return EndsWithNoCase(name, ".LBA");
}

bool SaveName_IsAtomicTemp(const char *name) {
    if (name == NULL)
        return false;

    /* Walk every ".LBA.tmp." occurrence; accept only when the remainder is
       exactly <digits>.<digits> to the end (the writer's pid + counter). */
    const char *scan = name;
    const size_t needleLen = strlen(".LBA.tmp.");
    while (*scan != '\0') {
        /* Case-insensitive match of ".LBA.tmp." at this position. */
        bool here = true;
        const char *needle = ".LBA.tmp.";
        for (size_t i = 0; i < needleLen; i++) {
            if (scan[i] == '\0' ||
                tolower((unsigned char)scan[i]) != tolower((unsigned char)needle[i])) {
                here = false;
                break;
            }
        }

        if (here) {
            const char *p = scan + needleLen;
            int digits = 0;
            while (*p >= '0' && *p <= '9') {
                p++;
                digits++;
            }
            if (digits > 0 && *p == '.') {
                p++;
                int digits2 = 0;
                while (*p >= '0' && *p <= '9') {
                    p++;
                    digits2++;
                }
                if (digits2 > 0 && *p == '\0')
                    return true;
            }
        }
        scan++;
    }
    return false;
}
