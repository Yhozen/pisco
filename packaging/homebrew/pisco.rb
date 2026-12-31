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
      url "https://github.com/Yhozen/pisco/releases/download/v0.5.0/pisco-macos-arm64.tar.gz"
      sha256 "d32a14ed3e882523071250f0527effba4fb06f2eccf335ae922495a4a15a486c"
    end
    on_intel do
      url "https://github.com/Yhozen/pisco/releases/download/v0.5.0/pisco-macos-x86_64.tar.gz"
      sha256 "13db72bc31d97613c081a57d2774cb31df9ddddc1acb00185c64ebdd46c247cd"
    end
  end

  on_linux do
    on_arm do
      url "https://github.com/Yhozen/pisco/releases/download/v0.5.0/pisco-linux-arm64.tar.gz"
      sha256 "f8e25ccf0c378ffff40954227b88f86a91ea349152fb1245e934fe0f660a01d8"
    end
    on_intel do
      url "https://github.com/Yhozen/pisco/releases/download/v0.5.0/pisco-linux-x86_64.tar.gz"
      sha256 "a57475d6a4c7a6f3ddb123ec230ef18f063226dcfe0cb4351189c692d155db73"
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
