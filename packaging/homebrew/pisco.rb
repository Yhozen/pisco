# SPDX-License-Identifier: GPL-2.0-or-later
# packaging/homebrew/pisco.rb: pisco as a Homebrew formula, over a release's archives (docs/research/homebrew.md).
# Not published: a tap (github.com/Yhozen/homebrew-pisco, Formula/pisco.rb) would hold a copy of this file.
#   brew tap-new --no-git yhozen/pisco && cp packaging/homebrew/pisco.rb "$(brew --repo yhozen/pisco)/Formula/"
#   brew install yhozen/pisco/pisco && brew test yhozen/pisco/pisco && brew audit --strict yhozen/pisco/pisco
# Each archive is a kit (packaging/kit.toml). It goes whole into libexec, so the program is libexec/bin/pisco and
# finds its kit around itself (crates/pisco/src/kit.rs). bin/pisco is a script that runs it with Homebrew's node
# first on the PATH (not an older one the PATH has first). wasi-sdk is not here: Homebrew has none, and pisco fetches
# the one packaging/toolchain.lock pins, checked by its sha256, into ~/.pisco/toolchain when a build first needs it.
# A release changes the four urls and sha256 (the release's SHA256SUMS). Since v0.3.0 pisco reads the installers
# itself and its builds run no Python, so neither innoextract, cabextract nor Python is here
# (docs/research/homebrew.md).
class Pisco < Formula
  desc "Runs programs for other systems as WebAssembly, in Node or a browser"
  homepage "https://github.com/Yhozen/pisco"
  license "GPL-2.0-or-later"

  livecheck do
    url :stable
    strategy :github_latest
  end

  depends_on "node"

  on_macos do
    on_arm do
      url "https://github.com/Yhozen/pisco/releases/download/v0.6.0/pisco-macos-arm64.tar.gz"
      sha256 "fb8dbebee8d1220105ea5d74461fe241a810cd74e4f2643148c339c481f2e82c"
    end
    on_intel do
      url "https://github.com/Yhozen/pisco/releases/download/v0.6.0/pisco-macos-x86_64.tar.gz"
      sha256 "874fccdfc81011dca8e9cb4e69990b3c6f9f0e4b0064b8fb9d816956e4bb6b3c"
    end
  end

  on_linux do
    on_arm do
      url "https://github.com/Yhozen/pisco/releases/download/v0.6.0/pisco-linux-arm64.tar.gz"
      sha256 "be34b549fef52ea892b18edadd1b833994d614b6d742d6ae05f5dee2e1c2b258"
    end
    on_intel do
      url "https://github.com/Yhozen/pisco/releases/download/v0.6.0/pisco-linux-x86_64.tar.gz"
      sha256 "6084195a775bad5eb6eb3667623e226694ff23f064ee5a774bdf5c1f31caecab"
    end
  end

  def install
    libexec.install Dir["*"]
    (bin/"pisco").write_env_script libexec/"bin/pisco", PATH: "#{formula_opt_bin("node")}:$PATH"
  end

  test do
    out = shell_output("#{bin}/pisco --version")
    assert_match "pisco #{version}", out
    assert_match "#{libexec} (a kit)", out
    assert_match "windows 386", shell_output("#{bin}/pisco base base/windows-x86:1")
    # pisco runs its apps with Node 24 or later
    system formula_opt_bin("node")/"node", "-e", "process.exit(process.versions.node.split('.')[0] >= 24 ? 0 : 1)"
  end
end
