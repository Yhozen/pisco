// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.spike;

import org.junit.runners.model.FrameworkMethod;
import org.junit.runners.model.InitializationError;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.internal.bytecode.InstrumentationConfiguration;

/**
 * W4. Robolectric never loads kotlin.* in its sandbox (they come from the test's own class loader). R8 has
 * renamed and repackaged parts of the app's Kotlin standard library (kotlin.o0 implements F0.a, say), so kotlin.*
 * loaded outside the sandbox and F0.* inside it clash: LinkageError, loader constraint violation. Load kotlin.* in
 * the sandbox like the rest of the app.
 */
public class Runner extends RobolectricTestRunner {
  public Runner(Class<?> c) throws InitializationError { super(c); }

  @Override
  protected InstrumentationConfiguration createClassLoaderConfig(FrameworkMethod m) {
    InstrumentationConfiguration.Builder b = new InstrumentationConfiguration.Builder(super.createClassLoaderConfig(m));
    b.packagesToNotAcquire.remove("kotlin.");
    return b.build();
  }
}
