package org.lbalab.lba2cc;

import android.content.Intent;
import android.content.pm.ApplicationInfo;

import java.util.ArrayList;

/**
 * SDLActivity subclass that forwards launch-intent extras to the engine as
 * command-line arguments, so the CLI control harness (--exec / --tick /
 * --load / --resolution ... see docs/CONTROL.md) is drivable on Android:
 *
 *   adb shell am start -n org.lbalab.lba2cc/.LBA2Activity \
 *       --es lba2cc.argline "'--exec' 'perftrace autodump /sdcard/lba2cc/bench/run.txt' '--tick' '600'"
 *
 * Two extras are recognized:
 *   lba2cc.args    (string-array) -- exact argv, no parsing. From adb:
 *                  --esa lba2cc.args "--tick,600" (commas separate; escape
 *                  literal commas as \,).
 *   lba2cc.argline (string)       -- one line, tokenized on whitespace with
 *                  single-quote grouping, so --exec payloads containing
 *                  spaces/semicolons/commas need no escaping. Takes effect
 *                  only when lba2cc.args is absent.
 *
 * Safety: extras are honored only when the APK is debuggable (the CI/dev
 * builds). Release builds ignore them, so a third-party app launching the
 * exported activity with crafted extras cannot inject arguments.
 *
 * The engine side needs no changes: SDLActivity.getArguments() feeds argv to
 * SDL_main, the same path desktop uses.
 */
public class LBA2Activity extends org.libsdl.app.SDLActivity {

    @Override
    protected String[] getArguments() {
        try {
            if ((getApplicationInfo().flags & ApplicationInfo.FLAG_DEBUGGABLE) == 0) {
                return new String[0];
            }
            Intent intent = getIntent();
            if (intent == null) {
                return new String[0];
            }
            String[] args = intent.getStringArrayExtra("lba2cc.args");
            if (args != null) {
                return args;
            }
            String argline = intent.getStringExtra("lba2cc.argline");
            if (argline != null) {
                return tokenize(argline);
            }
        } catch (Throwable t) {
            // Never let harness plumbing break a normal launch.
        }
        return new String[0];
    }

    /** Whitespace tokenizer with single-quote grouping: {@code a 'b c' d} → ["a", "b c", "d"]. */
    static String[] tokenize(String line) {
        ArrayList<String> out = new ArrayList<String>();
        StringBuilder cur = new StringBuilder();
        boolean quoted = false;
        boolean started = false;
        for (int i = 0; i < line.length(); i++) {
            char c = line.charAt(i);
            if (c == '\'') {
                quoted = !quoted;
                started = true; // '' is a valid empty token
            } else if (!quoted && (c == ' ' || c == '\t')) {
                if (started) {
                    out.add(cur.toString());
                    cur.setLength(0);
                    started = false;
                }
            } else {
                cur.append(c);
                started = true;
            }
        }
        if (started) {
            out.add(cur.toString());
        }
        return out.toArray(new String[0]);
    }
}
