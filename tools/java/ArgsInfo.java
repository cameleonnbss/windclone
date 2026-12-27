// WindClone — outil interne en Java : inspecte les arguments recus (lot 7).
// Compile avec le JDK 17 puis empaquete en jar : /lib/java/argsinfo.jar
public class ArgsInfo {
    public static void main(String[] args) {
        System.out.println("java argsinfo: argc = " + args.length);
        for (int i = 0; i < args.length; i++) {
            System.out.println("arg: " + args[i]);
        }
    }
}
