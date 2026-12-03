package org.ppsspp.ppsspp;

import android.content.Context;
import android.media.AudioAttributes;
import android.media.MediaPlayer;
import android.net.Uri;
import android.util.Log;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;
import java.io.OutputStream;

// ZetaPSP: musik latar (BGM) sederhana lewat MediaPlayer. Format params: "play|loop|volume|path".
public class ZetaBgm {
	private static final String TAG = "ZetaBgm";
	private static MediaPlayer player;
	private static boolean wantPlay = false;
	private static boolean loop = true;
	private static int volume = 60;
	private static String path = "";
	private static String loadedKey = "";
	private static boolean activityPaused = false;

	public static synchronized void apply(Context ctx, String params) {
		try {
			String[] p = params.split("\\|", 4);
			if (p.length < 4) return;
			wantPlay = p[0].equals("1");
			loop = p[1].equals("1");
			volume = Integer.parseInt(p[2]);
			path = p[3];
			update(ctx);
		} catch (Exception e) {
			Log.e(TAG, "apply failed: " + e);
		}
	}

	public static synchronized void onActivityPause() {
		activityPaused = true;
		try {
			if (player != null && player.isPlaying()) player.pause();
		} catch (Exception e) {
			Log.e(TAG, e.toString());
		}
	}

	public static synchronized void onActivityResume(Context ctx) {
		activityPaused = false;
		update(ctx);
	}

	private static void release() {
		try {
			if (player != null) {
				player.release();
			}
		} catch (Exception e) {
			Log.e(TAG, e.toString());
		}
		player = null;
		loadedKey = "";
	}

	private static void update(Context ctx) {
		if (!wantPlay || path.isEmpty()) {
			release();
			return;
		}
		if (activityPaused) {
			return;
		}
		try {
			if (player == null || !path.equals(loadedKey)) {
				release();
				File f = resolveFile(ctx, path);
				if (f == null) return;
				MediaPlayer mp = new MediaPlayer();
				mp.setAudioAttributes(new AudioAttributes.Builder()
					.setUsage(AudioAttributes.USAGE_GAME)
					.setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
					.build());
				mp.setDataSource(f.getAbsolutePath());
				mp.prepare();
				player = mp;
				loadedKey = path;
			}
			player.setLooping(loop);
			float v = Math.max(0, Math.min(100, volume)) / 100.0f;
			player.setVolume(v, v);
			if (!player.isPlaying()) {
				player.start();
			}
		} catch (Exception e) {
			Log.e(TAG, "play failed: " + e);
			release();
		}
	}

	// Alamat content:// disalin ke penyimpanan privat aplikasi saat dipilih, jadi tetap bisa diputar setelah restart.
	private static File resolveFile(Context ctx, String p) {
		try {
			if (p.startsWith("content://")) {
				File out = new File(ctx.getFilesDir(), "zeta_bgm_" + Integer.toHexString(p.hashCode()) + ".bin");
				if (out.exists() && out.length() > 0) return out;
				File[] old = ctx.getFilesDir().listFiles();
				if (old != null) {
					for (File o : old) {
						if (o.getName().startsWith("zeta_bgm_")) o.delete();
					}
				}
				InputStream in = ctx.getContentResolver().openInputStream(Uri.parse(p));
				if (in == null) return null;
				OutputStream os = new FileOutputStream(out);
				byte[] buf = new byte[65536];
				int n;
				while ((n = in.read(buf)) > 0) {
					os.write(buf, 0, n);
				}
				os.close();
				in.close();
				return out;
			}
			File f = new File(p);
			return f.exists() ? f : null;
		} catch (Exception e) {
			Log.e(TAG, "resolve failed: " + e);
			return null;
		}
	}
}
