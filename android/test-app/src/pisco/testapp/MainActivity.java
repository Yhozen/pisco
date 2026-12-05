// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.testapp;

import android.app.Activity;
import android.os.Bundle;
import android.util.Log;
import android.widget.Button;
import android.widget.TextView;

/** The test app: a text, a field, a button that counts its presses and one that opens a dialog. */
public class MainActivity extends Activity {
  private int presses;

  @Override
  protected void onCreate(Bundle state) {
    super.onCreate(state);
    setContentView(R.layout.main);
    final TextView text = findViewById(R.id.text);
    Button b = findViewById(R.id.button);
    b.setOnClickListener(v -> {
      presses++;
      text.setText("Pressed " + presses + (presses == 1 ? " time" : " times"));
      Log.i("testapp", "pressed " + presses);
    });
    findViewById(R.id.dialog).setOnClickListener(v -> new android.app.AlertDialog.Builder(this)
        .setTitle("A dialog")
        .setMessage("A second window, composed over the first.")
        .setPositiveButton(android.R.string.ok, null)
        .show());
    Log.i("testapp", "onCreate done");
  }

  @Override
  protected void onResume() {
    super.onResume();
    Log.i("testapp", "onResume");
  }
}
