// Decompile functions to a text file.
//   -postScript Decompile.java <outfile> <addr> [addr ...]
// Creates the function first if Ghidra has none at the address.
import ghidra.app.script.GhidraScript;
import ghidra.app.decompiler.*;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import java.io.PrintWriter;

public class Decompile extends GhidraScript {
    @Override
    public void run() throws Exception {
        String[] a = getScriptArgs();
        DecompInterface d = new DecompInterface();
        d.openProgram(currentProgram);
        try (PrintWriter out = new PrintWriter(a[0])) {
            for (int i = 1; i < a.length; i++) {
                Address addr = toAddr(a[i]);
                Function f = getFunctionAt(addr);
                if (f == null) {
                    disassemble(addr);
                    f = createFunction(addr, null);
                }
                if (f == null) { out.println("// no function at " + a[i]); continue; }
                DecompileResults r = d.decompileFunction(f, 120, monitor);
                out.println("// ===== " + a[i] + " " + f.getName());
                out.println(r.decompileCompleted() ? r.getDecompiledFunction().getC() : "// failed: " + r.getErrorMessage());
            }
        }
    }
}
