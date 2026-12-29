package net.commandersonline.app;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.graphics.PorterDuff;
import android.graphics.Typeface;

import java.nio.ByteBuffer;
import java.util.ArrayList;

/**
 * The fonts of the game's GDI (AndroidFonts.cpp), drawn as the browser's page draws them on a 2D canvas: a system font
 * for the game's face, of the size it asks for, narrower or wider to its average width, one glyph at a time onto a bitmap
 * of the glyph's cell, whose coverage the engine copies. Called from the engine's thread only.
 */
final class EngineFonts {
	private static final class Font {
		Paint paint;
		float scaleX;
		int ascent;
		int descent;
		int average;
		int widest;
	}

	private static final ArrayList<Font> sFonts = new ArrayList<>();
	private static Bitmap sBitmap;
	private static Canvas sCanvas;

	static void init(Context context) {
	}

	/** The family of the system for a face of Windows. */
	private static Typeface typeface(String face, boolean bold) {
		String lower = face.toLowerCase();
		String family = lower.contains("times") || lower.contains("georgia") ? "serif"
			: lower.contains("courier") || lower.contains("consol") || lower.contains("mono") ? "monospace"
			: lower.contains("condensed") || lower.contains("narrow") ? "sans-serif-condensed" : "sans-serif";
		return Typeface.create(family, bold ? Typeface.BOLD : Typeface.NORMAL);
	}

	static int create(String face, int height, int width, boolean bold) {
		Font font = new Font();
		font.paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.SUBPIXEL_TEXT_FLAG);
		font.paint.setTypeface(typeface(face, bold));
		font.paint.setTextSize(Math.max(1, height));
		font.paint.setColor(Color.WHITE);
		float x = font.paint.measureText("x");
		// GDI makes a font of a given average width narrower or wider: the width of x, as tmAveCharWidth.
		font.scaleX = width > 0 && x > 0 ? width / x : 1f;
		font.paint.setTextScaleX(font.scaleX);
		Paint.FontMetrics metrics = font.paint.getFontMetrics();
		font.ascent = (int) Math.ceil(-metrics.ascent);
		font.descent = (int) Math.ceil(metrics.descent);
		font.average = Math.max(1, Math.round(font.paint.measureText("x")));
		float widest = 0;
		for (String c : new String[] { "W", "M", "@", "%", "&", "m", "w" })
			widest = Math.max(widest, font.paint.measureText(c));
		font.widest = (int) Math.ceil(widest) + 1;
		synchronized (sFonts) {
			sFonts.add(font);
			return sFonts.size() - 1;
		}
	}

	private static Font font(int id) {
		synchronized (sFonts) {
			return id >= 0 && id < sFonts.size() ? sFonts.get(id) : null;
		}
	}

	static int[] metrics(int id) {
		Font font = font(id);
		if (font == null)
			return new int[5];
		return new int[] { font.ascent + font.descent, font.ascent, font.descent, font.average, font.widest };
	}

	static int textWidth(int id, int character) {
		Font font = font(id);
		if (font == null)
			return 0;
		return Math.round(font.paint.measureText(String.valueOf((char) character)));
	}

	/** The coverage of the character at x, y (the top of its cell) on a cleared bitmap of the size, a byte a pixel. */
	static byte[] drawChar(int id, int character, int x, int y, int width, int height) {
		Font font = font(id);
		if (font == null || width <= 0 || height <= 0)
			return null;
		if (sBitmap == null || sBitmap.getWidth() < width || sBitmap.getHeight() < height) {
			sBitmap = Bitmap.createBitmap(Math.max(width, sBitmap != null ? sBitmap.getWidth() : 0),
				Math.max(height, sBitmap != null ? sBitmap.getHeight() : 0), Bitmap.Config.ALPHA_8);
			sCanvas = new Canvas(sBitmap);
		}
		sCanvas.drawColor(0, PorterDuff.Mode.CLEAR);
		sCanvas.drawText(String.valueOf((char) character), x, y + font.ascent, font.paint);
		ByteBuffer all = ByteBuffer.allocate(sBitmap.getRowBytes() * sBitmap.getHeight());
		sBitmap.copyPixelsToBuffer(all);
		byte[] out = new byte[width * height];
		int stride = sBitmap.getRowBytes();
		for (int row = 0; row < height; row++)
			System.arraycopy(all.array(), row * stride, out, row * width, width);
		return out;
	}
}
