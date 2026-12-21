// ExportCensus.java — Ghidra headless census export for the Incoming
// decompilation (batch 2). Analysis only: exports facts about the retail
// binary (function boundaries, call graph, references, strings, imports)
// as TSV for tools/build_ledger.py. No decompiled code is exported here.
//
// Usage (headless):
//   analyzeHeadless <projectDir> <projectName> -import incoming.exe \
//     -scriptPath tools -postScript ExportCensus.java <outputDir>
//
// Outputs in <outputDir>:
//   functions.tsv  entry, name, size, calling convention, thunk/external
//                  flags, symbol source, parameter count, caller/callee
//                  counts, xref-to-entry count
//   calls.tsv      caller entry -> callee entry (distinct edges)
//   refs.tsv       every reference: from, from-function entry (or blank),
//                  to, reference type, primary symbol at target, defined
//                  string value at target (or blank)
//   strings.tsv    defined string data: address, type, value
//   imports.tsv    external symbols: library, name, address
//   blocks.tsv     memory blocks: name, start, end, size, rwx flags

import java.io.BufferedWriter;
import java.io.File;
import java.io.FileWriter;
import java.io.PrintWriter;
import java.util.HashSet;
import java.util.Set;

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Data;
import ghidra.program.model.listing.Function;
import ghidra.program.model.listing.FunctionIterator;
import ghidra.program.model.listing.Listing;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.ReferenceIterator;
import ghidra.program.model.symbol.ReferenceManager;
import ghidra.program.model.symbol.Symbol;
import ghidra.program.model.symbol.SymbolIterator;
import ghidra.program.model.symbol.SymbolTable;

public class ExportCensus extends GhidraScript {

    private static String clean(String s) {
        if (s == null) {
            return "";
        }
        return s.replace('\t', ' ').replace('\r', ' ').replace('\n', ' ');
    }

    private static String hex(Address a) {
        return a == null ? "" : String.format("0x%08x", a.getOffset());
    }

    private PrintWriter writer(File dir, String name) throws Exception {
        return new PrintWriter(new BufferedWriter(new FileWriter(new File(dir, name))));
    }

    @Override
    protected void run() throws Exception {
        String[] args = getScriptArgs();
        if (args.length < 1) {
            throw new IllegalArgumentException("usage: ExportCensus.java <outputDir>");
        }
        File outDir = new File(args[0]);
        outDir.mkdirs();

        Listing listing = currentProgram.getListing();
        ReferenceManager refMgr = currentProgram.getReferenceManager();
        SymbolTable symTab = currentProgram.getSymbolTable();

        // ---- memory blocks ----
        try (PrintWriter w = writer(outDir, "blocks.tsv")) {
            w.println("name\tstart\tend\tsize\tread\twrite\texecute");
            for (MemoryBlock b : currentProgram.getMemory().getBlocks()) {
                w.printf("%s\t%s\t%s\t%d\t%b\t%b\t%b%n",
                        b.getName(), hex(b.getStart()), hex(b.getEnd()),
                        b.getSize(), b.isRead(), b.isWrite(), b.isExecute());
            }
        }

        // ---- functions + call graph ----
        int funcCount = 0;
        int edgeCount = 0;
        try (PrintWriter fw = writer(outDir, "functions.tsv");
             PrintWriter cw = writer(outDir, "calls.tsv")) {
            fw.println("entry\tname\tsize\tcalling_convention\tis_thunk\tthunk_target"
                    + "\tis_external\tsymbol_source\tparam_count\treturn_type"
                    + "\tcaller_count\tcallee_count\txref_to_entry_count\tsignature");
            cw.println("caller\tcallee\tcallee_name");
            FunctionIterator it = currentProgram.getFunctionManager().getFunctions(true);
            while (it.hasNext()) {
                Function f = it.next();
                funcCount++;
                Set<Function> callers = f.getCallingFunctions(monitor);
                Set<Function> callees = f.getCalledFunctions(monitor);
                int xrefCount = 0;
                ReferenceIterator xrefs = refMgr.getReferencesTo(f.getEntryPoint());
                while (xrefs.hasNext()) {
                    xrefs.next();
                    xrefCount++;
                }
                Function thunkTarget = f.isThunk() ? f.getThunkedFunction(false) : null;
                String cc = f.getCallingConventionName();
                fw.printf("%s\t%s\t%d\t%s\t%b\t%s\t%b\t%s\t%d\t%s\t%d\t%d\t%d\t%s%n",
                        hex(f.getEntryPoint()), clean(f.getName()),
                        f.getBody().getNumAddresses(),
                        cc == null ? "" : cc,
                        f.isThunk(),
                        thunkTarget == null ? "" : hex(thunkTarget.getEntryPoint()),
                        f.isExternal(),
                        f.getSymbol().getSource().toString(),
                        f.getParameterCount(),
                        clean(f.getReturnType().getName()),
                        callers.size(), callees.size(), xrefCount,
                        clean(f.getSignature().getPrototypeString()));
                Set<String> seen = new HashSet<>();
                for (Function callee : callees) {
                    String key = hex(callee.getEntryPoint());
                    if (seen.add(key)) {
                        cw.printf("%s\t%s\t%s%n", hex(f.getEntryPoint()), key,
                                clean(callee.getName()));
                        edgeCount++;
                    }
                }
            }
        }

        // ---- all references, with string/symbol annotation at target ----
        int refCount = 0;
        try (PrintWriter w = writer(outDir, "refs.tsv")) {
            w.println("from\tfrom_function\tto\treference_type\ttarget_symbol\ttarget_string");
            ReferenceIterator it =
                    refMgr.getReferenceIterator(currentProgram.getMinAddress());
            while (it.hasNext()) {
                Reference ref = it.next();
                Address from = ref.getFromAddress();
                Address to = ref.getToAddress();
                Function fromFunc = getFunctionContaining(from);
                Symbol sym = symTab.getPrimarySymbol(to);
                String stringVal = "";
                Data data = listing.getDefinedDataAt(to);
                if (data != null && data.hasStringValue()) {
                    Object v = data.getValue();
                    if (v != null) {
                        stringVal = clean(v.toString());
                    }
                }
                w.printf("%s\t%s\t%s\t%s\t%s\t%s%n",
                        hex(from),
                        fromFunc == null ? "" : hex(fromFunc.getEntryPoint()),
                        hex(to),
                        ref.getReferenceType().getName(),
                        sym == null ? "" : clean(sym.getName(true)),
                        stringVal);
                refCount++;
            }
        }

        // ---- defined strings ----
        int stringCount = 0;
        try (PrintWriter w = writer(outDir, "strings.tsv")) {
            w.println("address\ttype\tvalue");
            for (Data data : listing.getDefinedData(true)) {
                if (data.hasStringValue()) {
                    Object v = data.getValue();
                    w.printf("%s\t%s\t%s%n", hex(data.getAddress()),
                            data.getDataType().getName(),
                            v == null ? "" : clean(v.toString()));
                    stringCount++;
                }
            }
        }

        // ---- external (import) symbols ----
        int importCount = 0;
        try (PrintWriter w = writer(outDir, "imports.tsv")) {
            w.println("library\tname\taddress");
            SymbolIterator it = symTab.getExternalSymbols();
            while (it.hasNext()) {
                Symbol sym = it.next();
                String library = "";
                Symbol parent = sym.getParentSymbol();
                if (parent != null) {
                    library = parent.getName();
                }
                w.printf("%s\t%s\t%s%n", clean(library), clean(sym.getName()),
                        hex(sym.getAddress()));
                importCount++;
            }
        }

        println("ExportCensus: " + funcCount + " functions, " + edgeCount
                + " call edges, " + refCount + " references, " + stringCount
                + " defined strings, " + importCount + " external symbols -> "
                + outDir.getAbsolutePath());
    }
}
