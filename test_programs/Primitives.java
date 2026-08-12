public class Datatypes {
	public static void main(String[] args) {
		int    a = 0;
		a = 1;
		a = 2;
		a = 3;
		a = 999;

		float  b = 0;
		b = 1;
		b = 2;
		b = 3;
		b = 999;

		long   c = 0;
		c = 1;
		c = 2;
		c = 3;
		c = 999;

		double d = 0;
		d = 1;
		d = 2;
		d = 3;
		d = 999;

		int    e = a;
		float  f = b;
		long   g = c;
		double h = d;

		int[]    iarr = new int[32];
		float[]  farr = new float[32];
		long[]   larr = new long[32];
		double[] darr = new double[32];

		iarr[6] = a;
		farr[7] = b;
		larr[8] = c;
		darr[9] = d;

		a = iarr[6];
		b = farr[7];
		c = larr[8];
		d = darr[9];
	}
}
