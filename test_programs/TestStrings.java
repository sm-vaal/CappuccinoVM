public class TestStrings {
    public static void main(String[] args) {
        VMnatives._print("Write \"hello\" to test string comparison\n");

        String in = VMnatives._read(256);
        VMnatives._print("Read: " + in + "\n");

        if (in.equals("hello")) {
            VMnatives._print("equals() works!\n");
        } else {
            VMnatives._print("Wroooong\n");
        }

    }
}