// SPDX-License-Identifier: GPL-2.0-or-later
// Signs an APK (v1, v2, v3) with apksig: java -cp apksig.jar SignApk.java KEYSTORE PASS ALIAS IN OUT
import com.android.apksig.ApkSigner;
import java.io.File;
import java.io.FileInputStream;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.cert.X509Certificate;
import java.util.List;

public class SignApk {
  public static void main(String[] a) throws Exception {
    KeyStore ks = KeyStore.getInstance("PKCS12");
    try (FileInputStream in = new FileInputStream(a[0])) { ks.load(in, a[1].toCharArray()); }
    PrivateKey key = (PrivateKey) ks.getKey(a[2], a[1].toCharArray());
    X509Certificate cert = (X509Certificate) ks.getCertificate(a[2]);
    ApkSigner.SignerConfig sc = new ApkSigner.SignerConfig.Builder("pisco", key, List.of(cert)).build();
    new ApkSigner.Builder(List.of(sc)).setInputApk(new File(a[3])).setOutputApk(new File(a[4]))
        .setMinSdkVersion(21).build().sign();
  }
}
