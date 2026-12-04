// List instructions whose constants (immediates or literal-pool words) fall in
// a physical RAM range, with the function that holds them.
// Uncached aliases (0x40000000 bit) count too.
// Args: <lo hex> <hi hex> [out file]
// @category 1100D
import ghidra.app.script.GhidraScript;
import ghidra.program.model.listing.*;
import ghidra.program.model.address.*;
import ghidra.program.model.scalar.Scalar;
import ghidra.program.model.mem.*;
import ghidra.program.model.symbol.Reference;
import java.io.*;
import java.util.*;

public class RefsInRange extends GhidraScript {
    long lo, hi;

    boolean in(long v) {
        long p = v & 0xBFFFFFFFL;
        return p >= lo && p < hi;
    }

    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        lo = Long.parseLong(a[0].replace("0x", ""), 16);
        hi = Long.parseLong(a[1].replace("0x", ""), 16);
        PrintStream out = a.length > 2 ? new PrintStream(new FileOutputStream(a[2])) : System.out;
        Listing l = currentProgram.getListing();
        Memory mem = currentProgram.getMemory();
        FunctionManager fm = currentProgram.getFunctionManager();
        TreeMap<String, List<String>> byFunc = new TreeMap<>();
        InstructionIterator it = l.getInstructions(true);
        while (it.hasNext() && !monitor.isCancelled()) {
            Instruction ins = it.next();
            List<Long> vals = new ArrayList<>();
            for (int i = 0; i < ins.getNumOperands(); i++) {
                for (Object o : ins.getOpObjects(i)) {
                    if (o instanceof Scalar) vals.add(((Scalar) o).getUnsignedValue());
                }
            }
            // ldr rX, [pc, #imm]: the literal word
            for (Reference r : ins.getReferencesFrom()) {
                if (r.getReferenceType().isData()) {
                    try { vals.add(mem.getInt(r.getToAddress()) & 0xFFFFFFFFL); } catch (Exception e) {}
                }
            }
            for (long v : vals) {
                if (in(v)) {
                    Function f = fm.getFunctionContaining(ins.getAddress());
                    String fn = f == null ? "(no function)" : f.getName() + "@" + f.getEntryPoint();
                    byFunc.computeIfAbsent(fn, k -> new ArrayList<>())
                          .add(String.format("  %s  %08x  %s", ins.getAddress(), v, ins));
                }
            }
        }
        for (Map.Entry<String, List<String>> e : byFunc.entrySet()) {
            out.println(e.getKey());
            for (String s : e.getValue()) out.println(s);
        }
        out.close();
    }
}
