public class TestException {
    public static void main(String[] args) {
        VMnatives._print("== TESTING GENERIC EXCEPTION ==\n");
        try {
            except1();
            VMnatives._print("EXCEPTION NOT THROWN. ERROR\n");
        } catch (Exception e) {
            VMnatives._print("GENERIC EXCEPTION CAUGHT. MSG: ");
            VMnatives._print(e.getMessage());
            VMnatives._print("\n");
        }

        int a = 1;
        int b = 0;
        VMnatives._print("\n== TESTING ARITHMETICEXCEPTION ==\n");
        try {
            a = a / b;
            VMnatives._print("== EXCEPTION NOT THROWN. ERROR ==");
        } catch (ArithmeticException e) {
            VMnatives._print(e.getMessage());
            VMnatives._print(" EXCEPTION CAUGHT\n\n");
        }

        VMnatives._print("== TESTING EXCEPTION MATCHING ==\n");
        try {
            throw new RuntimeException("CORRECT");
        } catch (RuntimeException e) {
            VMnatives._print(e.getMessage());
            VMnatives._print("\n\n");
        } catch (Exception e) {
            VMnatives._print("EXCEPTION CAUGHT IN GENERIC BLOCK. ERROR\n");
        }       
    }

    public static void except1() throws Exception {
        except2();
    }

    public static void except2() throws Exception {
        except3();
    }

    public static void except3() throws Exception {
        throw new Exception("Exception message");
    }

}