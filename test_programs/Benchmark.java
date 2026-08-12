public class Benchmark {
    public static void main(String[] args) {
        int count = 0;
        
        // loop to test local variables, math, and branching
        for (int i = 0; i < 10_000_000; i++) {
            count += (i % 2 == 0) ? 1 : -1;
        }

        // plus system <clinit> for good measure
        System.out.println("Done: " + count);
    }
}