// SPDX-License-Identifier: GPL-2.0-or-later
package pisco.spike;

import java.io.IOException;
import java.net.InetAddress;
import java.net.InetSocketAddress;
import java.net.Proxy;
import java.net.ProxySelector;
import java.net.SocketAddress;
import java.net.URI;
import java.net.UnknownHostException;
import java.net.spi.InetAddressResolver;
import java.net.spi.InetAddressResolverProvider;
import java.util.List;
import java.util.Set;
import java.util.concurrent.ConcurrentSkipListSet;
import java.util.stream.Stream;

/**
 * Network dead end. Every proxy lookup gets a proxy on a closed local port (9, discard, nothing listens), and
 * every name lookup other than localhost fails. Both record what was asked.
 */
public final class DeadNet extends InetAddressResolverProvider {
  public static final Set<String> URIS = new ConcurrentSkipListSet<>();
  public static final Set<String> HOSTS = new ConcurrentSkipListSet<>();
  static final InetSocketAddress DEAD = new InetSocketAddress(InetAddress.getLoopbackAddress(), 9);

  public static void install() {
    ProxySelector.setDefault(new ProxySelector() {
      @Override public List<Proxy> select(URI uri) {
        URIS.add(uri.toString());
        String s = uri.getScheme();
        Proxy.Type t = ("http".equals(s) || "https".equals(s)) ? Proxy.Type.HTTP : Proxy.Type.SOCKS;
        return List.of(new Proxy(t, DEAD));
      }
      @Override public void connectFailed(URI uri, SocketAddress sa, IOException e) {}
    });
    for (String p : new String[] {"http", "https"}) {
      System.setProperty(p + ".proxyHost", "127.0.0.1");
      System.setProperty(p + ".proxyPort", "9");
      System.setProperty(p + ".nonProxyHosts", "");
    }
    System.setProperty("socksProxyHost", "127.0.0.1");
    System.setProperty("socksProxyPort", "9");
  }

  @Override public InetAddressResolver get(Configuration cfg) {
    return new InetAddressResolver() {
      @Override public Stream<InetAddress> lookupByName(String host, LookupPolicy p) throws UnknownHostException {
        if (host.equals("localhost") || host.equals("127.0.0.1")) return Stream.of(InetAddress.getLoopbackAddress());
        HOSTS.add(host);
        throw new UnknownHostException("dead-net: " + host);
      }
      @Override public String lookupByAddress(byte[] addr) throws UnknownHostException {
        HOSTS.add("reverse:" + java.util.Arrays.toString(addr));
        throw new UnknownHostException("dead-net reverse");
      }
    };
  }

  @Override public String name() { return "pisco-dead-net"; }
}
