// WindClone — outil interne en Java : analyse de texte (lot 7, 0.1.829).
// Compile avec le JDK 17 puis empaquete en jar : /lib/java/textstats.jar
// Usage: java -jar textstats.jar <code> <mot> [mot...]
public class TextStats {
    static final int VERSION = 829;
    static int words;
    static int lines;
    static int chars;
    static String lastWord = "";

    static boolean isLetter(char c) {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    static int letterClass(char c) {
        char l = c;
        if (l >= 'A' && l <= 'Z') l = (char) (l - 'A' + 'a');
        if (l == 'a' || l == 'e' || l == 'i' || l == 'o' || l == 'u' || l == 'y') return 1;
        if (l >= 'a' && l <= 'z') return 2;
        return 0;
    }

    static int countWords(String text) {
        int n = 0;
        boolean inWord = false;
        for (int i = 0; i < text.length(); i++) {
            char c = text.charAt(i);
            if (isLetter(c)) {
                if (!inWord) {
                    n++;
                    inWord = true;
                }
            } else {
                inWord = false;
            }
        }
        return n;
    }

    // Dense cases: javac emits a tableswitch.
    static String dense(int code) {
        switch (code) {
            case 1: return "un";
            case 2: return "deux";
            case 3: return "trois";
            default: return "inconnu";
        }
    }

    // Sparse cases: javac emits a lookupswitch.
    static String sparse(int code) {
        switch (code) {
            case 1: return "un";
            case 42: return "reponse";
            case 1000: return "mille";
            default: return "aucun";
        }
    }

    public static void main(String[] args) {
        if (args.length < 2) {
            System.out.println("usage: java -jar textstats.jar <code> <mot> [mot...]");
            System.exit(2);
        }
        int code = Integer.parseInt(args[0]);
        int vowels = 0;
        int consonants = 0;
        int other = 0;
        int[] freq = new int[26];
        StringBuilder joined = new StringBuilder();
        for (int i = 1; i < args.length; i++) {
            String a = args[i];
            lines++;
            chars += a.length();
            words += countWords(a);
            lastWord = a;
            if (i > 1) joined.append(',');
            joined.append(a);
            if (i == 1) System.out.println("java textstats upper: " + a.toUpperCase());
            for (int k = 0; k < a.length(); k++) {
                char c = a.charAt(k);
                int cls = letterClass(c);
                if (cls == 1) {
                    vowels++;
                } else if (cls == 2) {
                    consonants++;
                    char l = c;
                    if (l >= 'A' && l <= 'Z') l = (char) (l - 'A' + 'a');
                    freq[l - 'a'] = freq[l - 'a'] + 1;
                } else {
                    other++;
                }
            }
        }
        int max = 0;
        char best = '-';
        for (int i = 0; i < 26; i++) {
            if (freq[i] > max) {
                max = freq[i];
                best = (char) ('a' + i);
            }
        }
        String text = joined.toString();
        System.out.println("java textstats: lines=" + lines + " words=" + words + " chars=" + chars
                + " vowels=" + vowels + " consonants=" + consonants + " other=" + other);
        System.out.println("java textstats: freq max=" + best + " x" + max);
        System.out.println("java textstats: cmd=" + dense(code) + "/" + sparse(code));
        System.out.println("java textstats: joined=" + text);
        System.out.println("java textstats: num=" + Integer.parseInt(args[0]) + " abs=" + Math.abs(-7)
                + " max=" + Math.max(3, 9) + " version=" + String.valueOf(VERSION));
        boolean eq = lastWord.equals("Java");
        int empty = "".isEmpty() ? 1 : 0;
        String sample = "WindClone";
        int starts = sample.startsWith("Wind") ? 1 : 0;
        int ends = sample.endsWith("Clone") ? 1 : 0;
        int idx = sample.indexOf("Clone");
        String concat = "Wind".concat("Clone");
        System.out.println("java textstats: eq=" + (eq ? 1 : 0) + " empty=" + empty + " starts=" + starts
                + " ends=" + ends + " idx=" + idx + " concat=" + concat);
        System.err.println("java textstats: err ok last=" + lastWord.toLowerCase());
    }
}
