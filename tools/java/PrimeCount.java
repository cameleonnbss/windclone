// WindClone — outil interne en Java : compte les nombres premiers (lot 7).
// Compile avec le JDK 17 puis empaquete en jar : /lib/java/primecount.jar
public class PrimeCount {
    static boolean isPrime(int n) {
        for (int d = 2; d * d <= n; d++) {
            if (n % d == 0) return false;
        }
        return true;
    }

    static int countPrimes(int limit) {
        int count = 0;
        for (int n = 2; n <= limit; n++) {
            if (isPrime(n)) count++;
        }
        return count;
    }

    public static void main(String[] args) {
        int limit = 200;
        System.out.println("java primecount: " + countPrimes(limit));
    }
}
