// A simple helper class to test custom object instantiation and fields
class Calculator {
    public int result;
    public String operationName;

    public Calculator(String name) {
        this.operationName = name;
        this.result = 0;
    }

    public void add(int value) {
        this.result += value;
    }
}

public class JVMTestSuite {
    
    // Test 1: Pure math and recursion (invokestatic + branching)
    public static int fibonacci(int n) {
        if (n <= 1) {
            return n;
        }
        return fibonacci(n - 1) + fibonacci(n - 2);
    }

    // Test 2: In-place primitive array manipulation (newarray + loop math)
    public static void runBubbleSort(int[] arr) {
        int n = arr.length;
        for (int i = 0; i < n - 1; i++) {
            for (int j = 0; j < n - i - 1; j++) {
                if (arr[j] > arr[j + 1]) {
                    // Swap elements
                    int temp = arr[j];
                    arr[j] = arr[j + 1];
                    arr[j + 1] = temp;
                }
            }
        }
    }

    public static void main(String[] args) {
        VMnatives._print("=== STARTING CAPPUCCINO JVM TEST SUITE ===\n");

        // ------------------------------------------------------------
        // STEP 1: Test Direct Recursion & Control Flow
        // ------------------------------------------------------------
        VMnatives._print("1. Testing Recursion (Fibonacci)...\n");
        int fibReal = fibonacci(10); // Should be 55
        
        // This triggers your StringBuilder, append, and arraycopy hooks heavily!
        VMnatives._print("   Fibonacci(10) result: " + fibReal + " (Expected: 55)\n");

        // ------------------------------------------------------------
        // STEP 2: Test Object Instances & Fields (new, putfield, getfield)
        // ------------------------------------------------------------
        VMnatives._print("2. Testing Heap Objects & Instance Fields...\n");
        Calculator calc = new Calculator("Accumulator");
        
        for (int i = 1; i <= 100; i++) {
            calc.add(i); // Sum of 1 to 100 is 5050
        }
        
        VMnatives._print("   Calculator Name: " + calc.operationName + "\n");
        VMnatives._print("   Sum 1 to 100 result: " + calc.result + " (Expected: 5050)\n");

        // ------------------------------------------------------------
        // STEP 3: Test Primitive Arrays & Nested Loops (newarray, arraylength)
        // ------------------------------------------------------------
        VMnatives._print("3. Testing Primitive Arrays & Bubble Sort...\n");
        
        int[] numbers = new int[5];
        numbers[0] = 42;
        numbers[1] = 7;
        numbers[2] = 99;
        numbers[3] = 0;
        numbers[4] = -15;

        runBubbleSort(numbers);

        VMnatives._print("   Sorted array: " 
            + numbers[0] + ", " 
            + numbers[1] + ", " 
            + numbers[2] + ", " 
            + numbers[3] + ", " 
            + numbers[4] + " (Expected: -15, 0, 7, 42, 99)\n");

        // ------------------------------------------------------------
        // STEP 4: Complete Validation Check
        // ------------------------------------------------------------
        if (fibReal == 55 && calc.result == 5050 && numbers[0] == -15 && numbers[4] == 99) {
            VMnatives._print("\n>>> SUCCESS: All execution checks passed perfectly! <<<\n");
        } else {
            VMnatives._print("\n>>> ERROR: One or more computations corrupted memory! <<<\n");
        }
    }
}