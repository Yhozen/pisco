# SPDX-License-Identifier: GPL-2.0-or-later
# packaging/homebrew/pisco.rb: pisco as a Homebrew formula, over a release's archives (docs/research/homebrew.md).
# Not published: a tap (github.com/Yhozen/homebrew-pisco, Formula/pisco.rb) would hold a copy of this file.
#   brew tap-new --no-git yhozen/pisco && cp packaging/homebrew/pisco.rb "$(brew --repo yhozen/pisco)/Formula/"
#   brew install yhozen/pisco/pisco && brew test yhozen/pisco/pisco && brew audit --strict yhozen/pisco/pisco
# Each archive is a kit (packaging/kit.toml). It goes whole into libexec, so the program is libexec/bin/pisco and
# finds its kit around itself (crates/pisco/src/kit.rs). bin/pisco is a script that runs it with Homebrew's node
# first on the PATH (not an older one the PATH has first), and with Homebrew's innoextract and cabextract unless
# INNOEXTRACT or CABEXTRACT say others. python3 is macOS's, or Homebrew's on Linux. tools/*.sh run with /bin/bash
# (macOS: bash 3.2). wasi-sdk is not here: Homebrew has none, and pisco fetches the one packaging/toolchain.lock
# pins, checked by its sha256, into ~/.pisco/toolchain when a build first needs it.
# A release changes the four urls and sha256 (the release's SHA256SUMS). From v0.3.0 pisco reads the installers
# itself: innoextract, cabextract, their variables and their test lines go (docs/research/homebrew.md).
class Pisco < Formula
  desc "Runs programs for other systems as WebAssembly, in Node or a browser"
  homepage "https://github.com/Yhozen/pisco"
  license "GPL-2.0-or-later"

  livecheck do
    url :stable
    strategy :github_latest
  end

  depends_on "cabextract"
  depends_on "innoextract"
  depends_on "node"

  uses_from_macos "python"

  on_macos do
    on_arm do
      url "https://github.com/Yhozen/pisco/releases/download/v0.2.0/pisco-macos-arm64.tar.gz"
      sha256 "6de1c6bc5647eb53f63ac82344366719c78b44d4e638f34ecb00bb2c0190c96f"
    end
    on_intel do
      url "https://github.com/Yhozen/pisco/releases/download/v0.2.0/pisco-macos-x86_64.tar.gz"
      sha256 "0ecd0216ba3e26b0aa78c98f1d36e00eae0885260cf99573438408c6b014e065"
    end
  end

  on_linux do
    on_arm do
      url "https://github.com/Yhozen/pisco/releases/download/v0.2.0/pisco-linux-arm64.tar.gz"
      sha256 "feb06741b0651aa35462d2ee124bdb5cde6b9c095cbc33125db7c9001fc7b5d7"
    end
    on_intel do
      url "https://github.com/Yhozen/pisco/releases/download/v0.2.0/pisco-linux-x86_64.tar.gz"
      sha256 "004f20971a15339d317f7068ceaca03e25307fd9f16539803e245db5c9c5f288"
    end
  end

  def install
    libexec.install Dir["*"]
    (bin/"pisco").write_env_script libexec/"bin/pisco",
      PATH:        "#{formula_opt_bin("node")}:$PATH",
      INNOEXTRACT: "${INNOEXTRACT:-#{formula_opt_bin("innoextract")}/innoextract}",
      CABEXTRACT:  "${CABEXTRACT:-#{formula_opt_bin("cabextract")}/cabextract}"
  end

  test do
    out = shell_output("#{bin}/pisco --version")
    assert_match "pisco #{version}", out
    assert_match "#{libexec} (a kit)", out
    assert_match "windows 386", shell_output("#{bin}/pisco base base/windows-x86:1")
    ENV["PISCO_HOME"] = testpath/".pisco"
    tools = shell_output("#{bin}/pisco toolchain")
    assert_match "#{formula_opt_bin("innoextract")}/innoextract", tools
    assert_match "#{formula_opt_bin("cabextract")}/cabextract", tools
    # pisco runs its apps with Node 24 or later
    system formula_opt_bin("node")/"node", "-e", "process.exit(process.versions.node.split('.')[0] >= 24 ? 0 : 1)"
  end
end
