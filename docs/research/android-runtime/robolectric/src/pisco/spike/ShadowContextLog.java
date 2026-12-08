// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.spike;

import java.util.Map;
import java.util.concurrent.ConcurrentSkipListMap;
import org.robolectric.annotation.Implementation;
import org.robolectric.annotation.Implements;
import org.robolectric.shadows.ShadowContextImpl;

/** Robolectric's own ContextImpl shadow, plus a count of each getSystemService name asked for. */
@Implements(className = ShadowContextImpl.CLASS_NAME, isInAndroidSdk = false)
public class ShadowContextLog extends ShadowContextImpl {
  public static final Map<String, Integer> ASKED = new ConcurrentSkipListMap<>();

  @Implementation
  @Override
  protected Object getSystemService(String name) {
    ASKED.merge(String.valueOf(name), 1, Integer::sum);
    return super.getSystemService(name);
  }
}
