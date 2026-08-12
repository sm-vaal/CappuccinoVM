public class GarbageCollector {
    public static void main (String[] args) {

        String s = "ABCDE";
        GCHelper g = new GCHelper();

        for (int i = 0; i < 10_000_000; i++) {
            s = new String("ABCDE");
            g = new GCHelper();
        }

        VMnatives._print(s);
        VMnatives._print("\nCREATED 4*10^7 OBJECTS AND NO CRASH - GC SHOULD WORK!\n");
    }
}

class GCHelper {
    int a;
    Object o;
    char[] cs;

    public GCHelper() {
        a = 1;
        o = new Object();
        cs = new char[6];
    }
}
