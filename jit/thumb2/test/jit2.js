// Exercises Baseline paths that patch finished code or read return addresses.
function check(name, got, want) {
    print((got === want ? "ok   " : "FAIL ") + name + ": " + got + (got === want ? "" : " (want " + want + ")"));
}

// 1. Exceptions thrown from deep Baseline frames (return-address to IC entry lookups)
function thrower(n) { if (n === 0) throw new Error("bottom"); return thrower(n - 1) + 1; }
var caught = 0;
for (var i = 0; i < 200; i++) {
    try { thrower(20); } catch (e) { if (e.message === "bottom") caught++; }
}
check("exceptions", caught, 200);

// finally + rethrow
function fin(x) { try { if (x & 1) throw x; return x; } finally { x += 1000; } }
var s = 0;
for (var i = 0; i < 100; i++) { try { s += fin(i); } catch (e) { s -= e; } }
check("finally", s, -50);

// 2. Stack traces through JIT frames
function a1() { return a2(); }
function a2() { return new Error().stack.split("\n").length; }
var depth = 0;
for (var i = 0; i < 50; i++) depth = a1();
check("stack trace depth", depth >= 3, true);

// 3. GC while JIT code is live (tracing relocations in code)
var objs = [];
function alloc(i) { return { i: i, s: "x" + i, a: [i, i + 1] }; }
for (var i = 0; i < 200000; i++) { objs.push(alloc(i)); if (objs.length > 1000) objs = []; }
gc(); gc();
var t = 0;
for (var i = 0; i < 10000; i++) t += alloc(i).a[1];
check("gc + alloc", t, 50005000);

// 4. Profiler on and off (toggled jumps in Baseline code)
var enableProf = typeof enableGeckoProfiling === "function" ? enableGeckoProfiling : (typeof enableSPSProfiling === "function" ? enableSPSProfiling : null);
var disableProf = typeof disableGeckoProfiling === "function" ? disableGeckoProfiling : (typeof disableSPSProfiling === "function" ? disableSPSProfiling : null);
if (enableProf) {
    function prof(n) { var r = 0; for (var i = 0; i < n; i++) r += i % 7; return r; }
    var p1 = prof(10000);
    enableProf();
    var p2 = prof(10000);
    disableProf();
    var p3 = prof(10000);
    check("profiler toggle", p1 === p2 && p2 === p3, true);
} else {
    print("skip profiler (no enableGeckoProfiling)");
}

// 5. Debugger: onStep forces toggled calls on, then off (debug-mode OSR)
if (typeof Debugger === "function" && typeof newGlobal === "function") {
    var g = newGlobal();
    g.eval("function f(n) {\n var r = 0;\n for (var i = 0; i < n; i++) {\n r += i;\n }\n return r;\n}");
    for (var i = 0; i < 50; i++) g.f(100);           // warm up: Baseline code for f
    var dbg = new Debugger(g);
    var steps = 0;
    dbg.onEnterFrame = function (frame) {
        frame.onStep = function () { steps++; };
    };
    var r1 = g.f(10);
    dbg.onEnterFrame = undefined;
    dbg.removeAllDebuggees();
    var r2 = g.f(100);
    check("debugger result", r1 === 45 && r2 === 4950, true);
    check("debugger stepped", steps > 10, true);
    // breakpoint
    var dbg2 = new Debugger(g);
    var hits = 0;
    var fw = dbg2.addDebuggee(g).getOwnPropertyDescriptor("f").value;
    fw.script.setBreakpoint(fw.script.getLineOffsets(2)[0], { hit: function () { hits++; } });
    g.f(5); g.f(5);
    check("breakpoint hits", hits, 2);
    dbg2.removeAllDebuggees();
} else {
    print("skip debugger");
}

// 6. Generators and closures
function* gen(n) { for (var i = 0; i < n; i++) yield i * 2; }
var gs = 0;
for (var k = 0; k < 100; k++) for (var v of gen(50)) gs += v;
check("generators", gs, 245000);

print("jit2 done");
