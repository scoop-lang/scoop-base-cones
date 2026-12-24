import java.util.Arrays;

public final class JniProbe {
    private static native void start();
    private static native String roundTrip(String value, byte[] data);

    private static long increment(long n) { return n + 1; }

    private static String verify(String value, byte[] data) {
        if (value.equals("throw")) throw new IllegalArgumentException(value);
        if (!Arrays.equals(data, value.isEmpty() ? new byte[0] : new byte[] {0, -1, 127}))
            throw new AssertionError("byte array mismatch");
        return value;
    }

    public static void main(String[] args) {
        if (args.length == 1) System.load(args[0]);
        else System.loadLibrary("jni_probe");
        start();
        for (String value : new String[] {"", "中文\0\uD83D\uDE80"}) {
            byte[] data = value.isEmpty() ? new byte[0] : new byte[] {0, -1, 127};
            if (!value.equals(roundTrip(value, data))) throw new AssertionError("string mismatch");
        }
        try {
            roundTrip("throw", new byte[0]);
            throw new AssertionError("missing exception");
        } catch (IllegalArgumentException expected) {
            if (!"throw".equals(expected.getMessage())) throw expected;
        }
        System.out.println("Scoop JNI passed");
    }
}
