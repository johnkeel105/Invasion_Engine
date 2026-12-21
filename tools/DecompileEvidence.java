// DecompileEvidence.java — export Ghidra decompiler pseudocode for a short
// list of anchor functions (entry point, parser anchors) as ANALYSIS-ONLY
// evidence under docs/ghidra-evidence/. This output is never pasted into
// src/; the clean C tree is written from behaviour.
//
// Usage (headless, reusing the census project):
//   analyzeHeadless <projectDir> <projectName> -process incoming.exe \
//     -noanalysis -scriptPath tools \
//     -postScript DecompileEvidence.java <outputFile> <addr> [<addr> ...]

import java.io.BufferedWriter;
import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;

import ghidra.app.decompiler.DecompInterface;
import ghidra.app.decompiler.DecompileResults;
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;

public class DecompileEvidence extends GhidraScript {

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 2) {
            throw new IllegalArgumentException(
                    "usage: DecompileEvidence.java <outputFile> <addr> [<addr> ...]");
        }
        File out = new File(args[0]);
        out.getParentFile().mkdirs();

        DecompInterface decomp = new DecompInterface();
        decomp.openProgram(currentProgram);
        try (PrintWriter w = new PrintWriter(
                new BufferedWriter(new FileWriter(out)))) {
            w.println("/* ANALYSIS-ONLY EVIDENCE — Ghidra decompiler output for");
            w.println(" * anchor functions of the retail incoming.exe. Local");
            w.println(" * reference for behaviour; never copied into src/,");
            w.println(" * which is clean-room C written from behaviour. */");
            w.println();
            for (int i = 1; i < args.length; i++) {
                Address addr = toAddr(args[i]);
                Function f = getFunctionAt(addr);
                if (f == null) {
                    f = getFunctionContaining(addr);
                }
                w.println("/* ==== " + args[i] + " "
                        + (f == null ? "(no function)" : f.getName()) + " ==== */");
                if (f == null) {
                    w.println("/* no function found at this address */");
                    w.println();
                    continue;
                }
                DecompileResults res = decomp.decompileFunction(f, 120, monitor);
                if (res != null && res.getDecompiledFunction() != null) {
                    w.println(res.getDecompiledFunction().getC());
                } else {
                    w.println("/* decompilation failed: "
                            + (res == null ? "no result" : res.getErrorMessage())
                            + " */");
                }
                w.println();
            }
        } finally {
            decomp.dispose();
        }
        println("DecompileEvidence: wrote " + out.getAbsolutePath());
    }
}
