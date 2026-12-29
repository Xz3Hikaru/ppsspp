package org.ppsspp.ppsspp;

import android.app.Activity;
import android.content.ContentValues;
import android.content.Intent;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.provider.MediaStore;
import android.util.Base64;
import android.webkit.JavascriptInterface;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.Toast;

import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;

// ZetaPSP: layar ZetaHD. Halaman dan model AI ada di dalam APK (assets/zeta), jalan offline.
public class ZetaHdActivity extends Activity {
	private static final int PICK = 1;
	private ValueCallback<Uri[]> pending;
	private WebView web;

	@Override
	protected void onCreate(Bundle state) {
		super.onCreate(state);
		web = new WebView(this);
		web.getSettings().setJavaScriptEnabled(true);
		web.setWebViewClient(new WebViewClient() {
			@Override
			public boolean shouldOverrideUrlLoading(WebView view, String url) {
				return !url.startsWith("file:///android_asset/");
			}
		});
		web.setWebChromeClient(new WebChromeClient() {
			@Override
			public boolean onShowFileChooser(WebView view, ValueCallback<Uri[]> callback, FileChooserParams params) {
				if (pending != null) {
					pending.onReceiveValue(null);
				}
				pending = callback;
				Intent intent = new Intent(Intent.ACTION_GET_CONTENT);
				intent.addCategory(Intent.CATEGORY_OPENABLE);
				intent.setType("image/*");
				try {
					startActivityForResult(intent, PICK);
				} catch (Exception e) {
					pending = null;
					return false;
				}
				return true;
			}
		});
		web.addJavascriptInterface(new Bridge(), "ZetaBridge");
		setContentView(web);
		web.loadUrl("file:///android_asset/zeta/zetahd.html");
	}

	@Override
	protected void onActivityResult(int request, int result, Intent data) {
		super.onActivityResult(request, result, data);
		if (request == PICK && pending != null) {
			Uri uri = result == RESULT_OK && data != null ? data.getData() : null;
			pending.onReceiveValue(uri != null ? new Uri[]{uri} : null);
			pending = null;
		}
	}

	@Override
	protected void onDestroy() {
		web.destroy();
		super.onDestroy();
	}

	private class Bridge {
		@JavascriptInterface
		public String lang() {
			String value = getIntent().getStringExtra("lang");
			return value != null ? value : "";
		}

		@JavascriptInterface
		public void toast(final String text) {
			runOnUiThread(() -> Toast.makeText(ZetaHdActivity.this, text, Toast.LENGTH_LONG).show());
		}

		@JavascriptInterface
		public String save(String name, String base64) {
			try {
				byte[] bytes = Base64.decode(base64, Base64.DEFAULT);
				String safe = name.replaceAll("[^A-Za-z0-9._-]", "_");
				if (Build.VERSION.SDK_INT >= 29) {
					ContentValues values = new ContentValues();
					values.put(MediaStore.Images.Media.DISPLAY_NAME, safe);
					values.put(MediaStore.Images.Media.MIME_TYPE, "image/png");
					values.put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/ZetaHD");
					Uri uri = getContentResolver().insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, values);
					try (OutputStream out = getContentResolver().openOutputStream(uri)) {
						out.write(bytes);
					}
					return "OK:Pictures/ZetaHD";
				}
				File file = new File(getExternalFilesDir(Environment.DIRECTORY_PICTURES), safe);
				try (OutputStream out = new FileOutputStream(file)) {
					out.write(bytes);
				}
				return "OK:" + file.getAbsolutePath();
			} catch (Exception e) {
				return String.valueOf(e.getMessage());
			}
		}
	}
}
