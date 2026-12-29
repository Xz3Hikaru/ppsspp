package org.ppsspp.ppsspp;

import android.app.Activity;
import android.os.Bundle;
import android.view.Gravity;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.MediaController;
import android.widget.Toast;
import android.widget.VideoView;

// ZetaPSP: pemutar video dari folder PSP/Video.
public class ZetaVideoActivity extends Activity {
	private VideoView video;
	private int position = 0;

	@Override
	protected void onCreate(Bundle state) {
		super.onCreate(state);
		getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
		video = new VideoView(this);
		FrameLayout root = new FrameLayout(this);
		root.setBackgroundColor(0xFF000000);
		root.addView(video, new FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT, Gravity.CENTER));
		setContentView(root);
		MediaController controls = new MediaController(this);
		controls.setAnchorView(video);
		video.setMediaController(controls);
		video.setOnErrorListener((player, what, extra) -> {
			Toast.makeText(ZetaVideoActivity.this, "Video?", Toast.LENGTH_LONG).show();
			finish();
			return true;
		});
		String path = getIntent().getStringExtra("path");
		if (path == null) {
			finish();
			return;
		}
		video.setVideoPath(path);
		video.start();
	}

	@Override
	protected void onPause() {
		position = video.getCurrentPosition();
		video.pause();
		super.onPause();
	}

	@Override
	protected void onResume() {
		super.onResume();
		if (position > 0) {
			video.seekTo(position);
			video.start();
		}
	}
}
