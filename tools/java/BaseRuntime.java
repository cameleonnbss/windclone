// WindClone — outil interne en Java : classes de base du runtime (0.1.869).
// Compile avec le JDK 17 puis empaquete en jar : /lib/java/baseruntime.jar
// Usage: java -jar baseruntime.jar
public class BaseRuntime {
    public static void main(String[] args) {
        StringBuilder sb = new StringBuilder("Wind");
        sb.append("Clone");
        sb.reverse();
        System.out.println("java base: rev=" + sb.toString() + " len=" + sb.length());
        sb.reverse();

        String s = "  WindClone VM  ";
        String t = s.trim();
        System.out.println("java base: sb=" + sb.toString() + " trim=[" + t + "] repl=" + t.replace('W', 'w'));
        System.out.println("java base: upper=" + t.toUpperCase() + " lower=" + t.toLowerCase() + " eqi=" + t.equalsIgnoreCase("windclone vm"));
        System.out.println("java base: last=" + t.lastIndexOf("o") + " cmp=" + t.compareTo("WindClone VM"));

        char[] cs = t.toCharArray();
        System.out.println("java base: chars=" + cs.length + " first=" + (char) cs[0] + " sbchar=" + sb.charAt(0));
        System.out.println("java base: char=" + Character.isDigit('7') + " " + Character.isLetter('a') + " " + Character.isUpperCase('A') + " " + Character.toUpperCase('q') + " " + Character.toLowerCase('Q'));
        System.out.println("java base: num=" + Integer.toHexString(255) + " " + Long.parseLong("123456789012") + " " + Long.toString(42L) + " " + Integer.MAX_VALUE);
        System.out.println("java base: math=" + Math.abs(-9L) + " " + Math.max(3L, 5L) + " " + Math.min(3, 5) + " " + Math.floorDiv(7, 2));

        int[] src = new int[3];
        src[0] = 4;
        src[1] = 8;
        src[2] = 15;
        int[] dst = new int[3];
        System.arraycopy(src, 0, dst, 0, 3);
        System.out.println("java base: copy=" + dst[0] + "," + dst[1] + "," + dst[2]);
    }
}
