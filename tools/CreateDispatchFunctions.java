// CreateDispatchFunctions.java — Ghidra pre-script for the Incoming
// census. The keyword dispatch tables in .data (four NULL-terminated
// {const char *keyword; void *handler;} tables at 0x004d0070,
// 0x004d01e0, 0x004d0488, 0x004d0670) point at ILT jump stubs; the
// handlers behind them have no call xref, so auto-analysis alone
// misses some of them entirely (31 of 193 in the first census run).
// This script creates functions at every dispatch handler stub and at
// its jmp target before analysis, so the census denominator includes
// them with real sizes and call-graph edges.
//
// Usage (headless):
//   analyzeHeadless <projectDir> <projectName> -import incoming.exe \
//     -scriptPath tools -preScript CreateDispatchFunctions.java \
//     -postScript ExportCensus.java <outputDir>

import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryAccessException;

public class CreateDispatchFunctions extends GhidraScript {

    private static final long TABLE_START = 0x004d0070L;
    private static final long TABLE_END = 0x004d0698L; // last terminator
    private static final long TEXT_LO = 0x00401000L;
    private static final long TEXT_HI = 0x004aacA8L;

    @Override
    protected void run() throws Exception {
        Memory mem = currentProgram.getMemory();
        int entries = 0;
        int createdStubs = 0;
        int createdHandlers = 0;
        for (long va = TABLE_START; va < TABLE_END; va += 8) {
            Address slot = toAddr(va);
            int keywordPtr;
            int handler;
            try {
                keywordPtr = mem.getInt(slot);
                handler = mem.getInt(slot.add(4));
            } catch (MemoryAccessException e) {
                continue;
            }
            if (keywordPtr == 0 && handler == 0) {
                continue; // table terminator
            }
            long handlerVa = handler & 0xffffffffL;
            if (handlerVa < TEXT_LO || handlerVa >= TEXT_HI) {
                continue; // e.g. the "<<" entry with a null handler
            }
            entries++;
            Address stub = toAddr(handlerVa);
            if (getFunctionAt(stub) == null) {
                disassemble(stub);
                if (createFunction(stub, null) != null) {
                    createdStubs++;
                }
            }
            // ILT stub: E9 rel32 -> real handler.
            try {
                if ((mem.getByte(stub) & 0xff) == 0xe9) {
                    int rel = mem.getInt(stub.add(1));
                    long targetVa = handlerVa + 5 + rel;
                    if (targetVa >= TEXT_LO && targetVa < TEXT_HI) {
                        Address target = toAddr(targetVa);
                        if (getFunctionAt(target) == null) {
                            disassemble(target);
                            if (createFunction(target, null) != null) {
                                createdHandlers++;
                            }
                        }
                    }
                }
            } catch (MemoryAccessException e) {
                println("CreateDispatchFunctions: cannot read stub at " + stub);
            }
        }
        println("CreateDispatchFunctions: " + entries + " dispatch entries, "
                + createdStubs + " stub functions created, "
                + createdHandlers + " handler functions created");
    }
}
