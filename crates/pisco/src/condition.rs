// SPDX-License-Identifier: GPL-2.0-or-later
//! Whether a WiX Burn bundle installs a package on the PC a base stands for (docs/spec/recipe.md#a-burn-bundles-files):
//! the package's InstallCondition, read as Burn reads it. The language is that of WiX's burn/engine/condition.cpp, the
//! variables those of its variable.cpp, and a RegistrySearch gives what its search.cpp would find. A condition has three
//! answers here: true, false, and not known (None), for one that asks for something a base does not say, or that Burn
//! could not read either. Only a package whose condition is certainly false is left out.
use std::collections::BTreeMap;

/// The PC a base stands for, as far as a bundle asks: None for a platform that is no PC with Windows
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Pc { X86, X64 }
impl Pc {
    pub fn of(platform: &str) -> Option<Pc> { match platform { "windows-x86" => Some(Pc::X86), "windows-x64" | "xbox-series" => Some(Pc::X64), _ => None } }
}

/// A variable's value (burn/engine/variant.cpp). `Version(None)`: a version that is there, its number not known
#[derive(Clone, PartialEq, Debug)]
enum Value { Unset, Text(String), Number(i64), Version(Option<u64>), Unknown }

pub struct Variables(BTreeMap<String, Value>);
impl Variables {
    /// What Burn sets itself, and what the manifest's searches find: PROCESSOR_ARCHITECTURE in the machine's
    /// environment, the one value a search is known to give. Any other variable is not known
    pub fn new(manifest: &str, pc: Option<Pc>) -> Variables {
        let mut v = Variables(BTreeMap::new());
        let Some(pc) = pc else { return v };
        // (RtlGetVersion's major and minor. windows-x86's are the recipe's to set, in its [registry]: not known here)
        let ten = Value::Version(Some(10 << 48));
        let (nt, nt64, native, processor, name) = match pc {
            Pc::X64 => (ten.clone(), ten, Value::Number(0x8664), 9, "AMD64"),
            Pc::X86 => (Value::Version(None), Value::Unset, Value::Unknown, 0, "x86"),
        };
        for (k, x) in [("VersionNT", nt), ("VersionNT64", nt64), ("NativeMachine", native), ("ProcessorArchitecture", Value::Number(processor))] { v.0.insert(k.into(), x); }
        let mut set_by: BTreeMap<String, usize> = BTreeMap::new();
        for tag in ["DirectorySearch", "FileSearch", "RegistrySearch", "MsiComponentSearch", "MsiProductSearch", "MsiFeatureSearch"] {
            for s in crate::installers::xml_elements(manifest, tag) { if let Some(x) = s.get("Variable") { *set_by.entry(x.clone()).or_default() += 1; } }
        }
        for s in crate::installers::xml_elements(manifest, "RegistrySearch") {
            let is = |k: &str, want: &str| s.get(k).is_some_and(|x| x.eq_ignore_ascii_case(want));
            let Some(variable) = s.get("Variable") else { continue };
            if set_by[variable] == 1 && !v.0.contains_key(variable) && is("Root", "HKLM") && is("Key", r"SYSTEM\CurrentControlSet\Control\Session Manager\Environment")
                && is("Value", "PROCESSOR_ARCHITECTURE") && is("Type", "value") && is("VariableType", "string")
                && s.get("Condition").is_none_or(|c| c.is_empty() || evaluate(c, &v) == Some(true)) { v.0.insert(variable.clone(), Value::Text(name.into())); }
        }
        v
    }
    fn get(&self, name: &str) -> Value { self.0.get(name).cloned().unwrap_or(Value::Unknown) }
}

#[derive(Clone, PartialEq, Debug)]
enum Token { End, Or, And, Not, Open, Close, Compare { op: &'static str, any_case: bool }, Name(String), Is(Value) }

/// The condition's symbols, or None where Burn finds an error (NextSymbol)
fn tokens(s: &str) -> Option<Vec<Token>> {
    let c: Vec<char> = s.chars().collect();
    let at = |i: usize| c.get(i).copied().unwrap_or('\0');
    let word = |x: char| x.is_ascii_alphanumeric() || x == '_';
    let (mut out, mut i) = (Vec::new(), 0);
    while i < c.len() {
        let from = i;
        match c[i] {
            ' ' | '\t' => { i += 1; continue; }
            '(' => { i += 1; out.push(Token::Open); }
            ')' => { i += 1; out.push(Token::Close); }
            '~' | '<' | '>' | '=' => {
                let any_case = c[i] == '~'; if any_case { i += 1; }
                let op = ["<=", "<<", "<>", ">=", ">>", "><", "<", ">", "="].into_iter().find(|op| op.chars().enumerate().all(|(k, x)| at(i + k) == x))?;
                i += op.len(); out.push(Token::Compare { op, any_case });
            }
            '"' => {
                let end = (i + 1..c.len()).find(|&k| c[k] == '"')?;
                out.push(Token::Is(Value::Text(c[i + 1..end].iter().collect()))); i = end + 1;
            }
            '-' | '0'..='9' => {
                i += 1; while at(i).is_ascii_digit() { i += 1; }
                if at(i).is_alphabetic() || at(i) == '_' { return None; }
                out.push(Token::Is(Value::Number(c[from..i].iter().collect::<String>().parse().ok()?)));
            }
            'v' if at(i + 1).is_ascii_digit() => {   // v<up to four numbers of 16 bits>
                i += 1; while at(i).is_ascii_digit() || at(i) == '.' { i += 1; }
                let text: String = c[from + 1..i].iter().collect();
                let parts: Vec<u16> = text.split('.').map(|p| p.parse().ok()).collect::<Option<_>>()?;
                if parts.len() > 4 { return None; }
                out.push(Token::Is(Value::Version(Some((0..4).fold(0, |v, k| v << 16 | *parts.get(k).unwrap_or(&0) as u64)))));
            }
            x if word(x) => {
                while word(at(i)) { i += 1; }
                let name: String = c[from..i].iter().collect();
                out.push(match name.to_ascii_uppercase().as_str() { "OR" => Token::Or, "AND" => Token::And, "NOT" => Token::Not, _ => Token::Name(name) });
            }
            _ => return None,
        }
    }
    Some(out)
}

/// Whether the condition is true: None when that is not known, or when it is not a condition Burn reads
pub fn evaluate(condition: &str, variables: &Variables) -> Option<bool> {
    let mut p = Parser { tokens: tokens(condition)?, at: 0, depth: 0, variables };
    let answer = p.expression()?;
    if p.next() == Token::End { answer } else { None }
}
/// Each step's answer is None for an error in the condition, Some(None) for one that is not known
struct Parser<'a> { tokens: Vec<Token>, at: usize, depth: usize, variables: &'a Variables }
impl Parser<'_> {
    fn peek(&self) -> Token { self.tokens.get(self.at).cloned().unwrap_or(Token::End) }
    fn next(&mut self) -> Token { let t = self.peek(); self.at += 1; t }
    fn expression(&mut self) -> Option<Option<bool>> {
        let mut a = self.all()?;
        while self.peek() == Token::Or { self.at += 1; let b = self.all()?; a = if a == Some(true) || b == Some(true) { Some(true) } else if a.is_none() || b.is_none() { None } else { Some(false) }; }
        Some(a)
    }
    fn all(&mut self) -> Option<Option<bool>> {
        let mut a = self.factor()?;
        while self.peek() == Token::And { self.at += 1; let b = self.factor()?; a = if a == Some(false) || b == Some(false) { Some(false) } else if a.is_none() || b.is_none() { None } else { Some(true) }; }
        Some(a)
    }
    fn factor(&mut self) -> Option<Option<bool>> {
        if self.peek() == Token::Not { self.at += 1; return Some(self.term()?.map(|x| !x)); }   // (one NOT: Burn reads a term after it)
        self.term()
    }
    fn term(&mut self) -> Option<Option<bool>> {
        if self.peek() == Token::Open {
            self.at += 1; self.depth += 1; if self.depth > 64 { return None; }
            let a = self.expression()?; self.depth -= 1;
            return if self.next() == Token::Close { Some(a) } else { None };
        }
        let left = self.value()?;
        if let Token::Compare { op, any_case } = self.peek() { self.at += 1; let right = self.value()?; return Some(compare(op, any_case, &left, &right)); }
        Some(match left { Value::Unset => Some(false), Value::Text(t) => Some(!t.is_empty()), Value::Number(n) => Some(n != 0), Value::Version(Some(v)) => Some(v != 0), Value::Version(None) => Some(true), Value::Unknown => None })
    }
    fn value(&mut self) -> Option<Value> { match self.next() { Token::Name(n) => Some(self.variables.get(&n)), Token::Is(v) => Some(v), _ => None } }
}
/// Burn's CompareValues, where the answer is sure: a text's order is the locale's, and a text beside a number or a
/// version is converted, so neither is known here
fn compare(op: &str, any_case: bool, a: &Value, b: &Value) -> Option<bool> {
    fn numbers<T: Ord>(op: &str, a: T, b: T) -> Option<bool> { Some(match op { "<" => a < b, ">" => a > b, "<=" => a <= b, ">=" => a >= b, "=" => a == b, "<>" => a != b, _ => return None }) }
    match (a, b) {
        (Value::Unknown | Value::Version(None), _) | (_, Value::Unknown | Value::Version(None)) => None,
        (Value::Text(a), Value::Text(b)) => {
            if !a.is_ascii() || !b.is_ascii() { return None; }
            let (a, b) = if any_case { (a.to_ascii_lowercase(), b.to_ascii_lowercase()) } else { (a.clone(), b.clone()) };
            match op { "=" => Some(a == b), "<>" => Some(a != b), "><" => Some(a.contains(&b)), "<<" => Some(a.starts_with(&b)), ">>" => Some(a.ends_with(&b)), _ => None }
        }
        (Value::Number(a), Value::Number(b)) => match op { "><" => Some(a & b != 0), "<<" => Some((a >> 16) & 0xFFFF == *b), ">>" => Some(a & 0xFFFF == *b), _ => numbers(op, a, b) },
        (Value::Version(Some(a)), Value::Version(Some(b))) if !any_case => numbers(op, a, b),
        (Value::Version(_), Value::Version(_)) => None,   // (Burn: an error)
        (Value::Text(_), Value::Number(_) | Value::Version(_)) | (Value::Number(_) | Value::Version(_), Value::Text(_)) => None,
        _ => Some(op == "<>"),   // (a variable that is not set, or a number beside a version: only "is not" holds)
    }
}

/// The Windows Installer packages (their payload's Id, which is their first PayloadRef's) that the bundle certainly does
/// not install on this PC, each with its InstallCondition. One payload that two packages install is left out by both
pub fn left_out(manifest: &str, pc: Option<Pc>) -> BTreeMap<String, String> {
    let variables = Variables::new(manifest, pc);
    let (mut out, mut installed) = (BTreeMap::new(), Vec::new());
    for part in manifest.split("<MsiPackage").skip(1).filter(|p| p.starts_with(char::is_whitespace)) {
        let part = format!("<MsiPackage{}", part.split("</MsiPackage>").next().unwrap_or(""));
        let Some(payload) = crate::installers::xml_elements(&part, "PayloadRef").first().and_then(|p| p.get("Id").cloned()) else { continue };
        let condition = crate::installers::xml_elements(&part, "MsiPackage").first().and_then(|p| p.get("InstallCondition").cloned()).unwrap_or_default();
        if !condition.is_empty() && evaluate(&condition, &variables) == Some(false) { out.insert(payload, condition); } else { installed.push(payload); }
    }
    for p in installed { out.remove(&p); }
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    const SEARCH: &str = r#"<RegistrySearch Id="a" Variable="Arm64_Check" Root="HKLM" Key="SYSTEM\CurrentControlSet\Control\Session Manager\Environment" Value="PROCESSOR_ARCHITECTURE" Type="value" VariableType="string" /><FileSearch Id="f" Variable="Found" Path="[SystemFolder]ucrtbase.dll" Type="exists" />"#;
    fn on(pc: Pc, c: &str) -> Option<bool> { evaluate(c, &Variables::new(SEARCH, Some(pc))) }
    #[test]
    fn conditions_as_burn_reads_them() {
        let (yes, no, open) = (Some(true), Some(false), None);
        for (condition, x64, x86) in [
            // Microsoft's: the x64 packages and the ARM64 one of the Visual C++ 14.40 redistributable
            (r#"(VersionNT64) AND NOT (Arm64_Check = "ARM64")"#, yes, no), (r#"Arm64_Check = "ARM64""#, no, no), ("VersionNT = v6.3 AND NOT VersionNT64", no, open),
            ("VersionNT", yes, yes), ("NOT VersionNT64", no, yes), ("VersionNT64 >= v6.1", yes, no), ("VersionNT64 <> v6.1", yes, yes), ("VersionNT64 = v10.0.0.0", yes, no),
            ("VersionNT >= v6.0", yes, open), ("VersionNT ~= v10.0", open, open), ("NativeMachine = 43620", no, open), ("ProcessorArchitecture = 9", yes, no), ("ProcessorArchitecture = 12", no, no),
            (r#"Arm64_Check ~= "amd64""#, yes, no), (r#"Arm64_Check = "amd64""#, no, no), (r#"Arm64_Check << "AMD""#, yes, no), (r#"Arm64_Check ~>> "D64""#, yes, no), (r#"Arm64_Check >< "64""#, yes, no),
            (r#"Arm64_Check < "B""#, open, open), ("Arm64_Check = 5", open, open), ("Arm64_Check", yes, yes),
            // what a base does not say is not known, and stays so unless the rest decides
            ("Found", open, open), ("NOT Found", open, open), ("Found AND 0", no, no), ("Found OR 1", yes, yes), ("0 AND Found", no, no), ("Found AND 1", open, open), ("Found OR 0", open, open), ("SomethingElse = 1", open, open),
            // AND before OR, in whatever case; numbers, texts, versions
            ("1 or 0 and 0", yes, yes), ("(1 OR 0) AND 0", no, no), ("not 0", yes, yes), ("-1 < 0", yes, yes), ("6 >< 2", yes, yes), ("65537 << 1", yes, yes), ("65537 >> 1", yes, yes), ("5 = v5", no, no), ("5 <> v5", yes, yes), ("\"\"", no, no),
            ("v1.2 < v1.2.0.1", yes, yes), ("v1.10 > v1.9", yes, yes),
            // not conditions: Burn stops at them
            ("", open, open), ("NOT NOT 0", open, open), ("0 AND", open, open), ("(0", open, open), ("0)", open, open), ("0 0", open, open), ("\"a", open, open), ("0 = 0 = 0", open, open), ("v1.2.3.4.5", open, open), ("v70000", open, open), ("1a", open, open), ("0 & 1", open, open), ("~ 1", open, open), ("99999999999999999999", open, open),
        ] { assert_eq!((on(Pc::X64, condition), on(Pc::X86, condition)), (x64, x86), "{condition}"); }
        assert_eq!(evaluate(&"(".repeat(100_000), &Variables::new("", Some(Pc::X64))), None);
        // a platform that is no PC: nothing is known, so nothing is left out
        assert_eq!(evaluate("VersionNT64", &Variables::new(SEARCH, None)), None);
        // a variable that two searches set, or one whose search has a condition of its own that is not known
        assert_eq!(evaluate(r#"Arm64_Check = "ARM64""#, &Variables::new(&format!(r#"{SEARCH}<FileSearch Id="g" Variable="Arm64_Check" Path="x" Type="path" />"#), Some(Pc::X64))), None);
        assert_eq!(evaluate(r#"Arm64_Check = "ARM64""#, &Variables::new(&SEARCH.replace("Root=", "Condition=\"Found\" Root="), Some(Pc::X64))), None);
        assert_eq!(evaluate(r#"Arm64_Check = "ARM64""#, &Variables::new(&SEARCH.replace("Root=", "Condition=\"VersionNT64\" Root="), Some(Pc::X64))), Some(false));
    }
    #[test]
    fn packages_left_out() {
        let m = format!(r#"{SEARCH}<Chain><MsuPackage Id="u" InstallCondition="0"><PayloadRef Id="u" /></MsuPackage><MsiPackage Id="x64" InstallCondition="VersionNT64 AND NOT (Arm64_Check = &quot;ARM64&quot;)"><MsiProperty Id="P" Value="1" /><PayloadRef Id="px64" /><PayloadRef Id="cab" /></MsiPackage>
            <MsiPackage Id="arm" InstallCondition="Arm64_Check = &quot;ARM64&quot;"><PayloadRef Id="parm" /><PayloadRef Id="cab2" /></MsiPackage><MsiPackage Id="always"><PayloadRef Id="pall" /></MsiPackage>
            <MsiPackage Id="twice" InstallCondition="0"><PayloadRef Id="pall" /></MsiPackage></Chain>"#);
        let ids = |pc| left_out(&m, pc).into_keys().collect::<Vec<_>>();
        assert_eq!(ids(Some(Pc::X64)), ["parm"]);
        assert_eq!(ids(Some(Pc::X86)), ["parm", "px64"]);
        assert_eq!(ids(None), [""; 0]);
    }
}
