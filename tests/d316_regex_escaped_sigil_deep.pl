# D316 deep: in a REGEX pattern, a backslash-escaped \@ / \$ is a LITERAL
# sigil (must NOT interpolate), while an unescaped $var / @arr still
# interpolates. Mirrors Mojo::Loader::load_class's
#   /^Can't locate \Q<class_to_path $class>\E in \@INC/
# check, which only catches a missing module when \@INC stays the literal
# text "@INC". Double-quoted strings are unaffected (the lexer's D51 \x02
# marker handles those), so a couple of string cases are regression guards.
use strict; use warnings;

my $foo = "BARVAL";
my @arr = ("a","b");

# --- escaped sigils are literal text in a regex ---
my $s1 = 'text $foo and @arr here';
print "1a esc-dollar literal   = ", ($s1 =~ m/\$foo/  ? 1 : 0), "\n";  # 1
print "1b esc-at literal       = ", ($s1 =~ m/\@arr/  ? 1 : 0), "\n";  # 1
print "1c unesc-dollar value   = ", ($s1 =~ m/$foo/   ? 1 : 0), "\n";  # 0 (BARVAL absent)
print "1d unesc-at value       = ", ($s1 =~ m/@arr/   ? 1 : 0), "\n";  # 0 ("a b" absent)

# --- unescaped sigils still interpolate ---
my $s2 = 'BARVAL and a b';
print "2a unesc-dollar match   = ", ($s2 =~ m/$foo/   ? 1 : 0), "\n";  # 1
print "2b unesc-at match       = ", ($s2 =~ m/@arr/   ? 1 : 0), "\n";  # 1
print "2c esc-dollar nomatch   = ", ($s2 =~ m/\$foo/  ? 1 : 0), "\n";  # 0
print "2d esc-at nomatch       = ", ($s2 =~ m/\@arr/  ? 1 : 0), "\n";  # 0

# --- the Loader.pm shape: escaped \@INC against a literal "@INC" ---
my $at = 'Can\'t locate Foo.pm in @INC at line 0.';   # single quotes: @INC literal
my $p  = 'Foo.pm';
print "3 loader-regex match    = ", ($at =~ m/^Can't locate \Q$p\E in \@INC/ ? 1 : 0), "\n";  # 1
print "4 loader-block match    = ", ($at =~ m/^Can't locate \Q@{[$p]}\E in \@INC/ ? 1 : 0), "\n";  # 1

# --- escaped \$ before a name is literal, not a capture/deref ---
my $s3 = 'a $1 b';
print "5 esc-dollar1 literal   = ", ($s3 =~ m/\$1/ ? 1 : 0), "\n";      # 1

# --- ordinary PCRE2 syntax is untouched ---
print "6 digit class           = ", ("x7y"  =~ m/\d/     ? 1 : 0), "\n";  # 1
print "7 space class           = ", ("a b"  =~ m/\s/     ? 1 : 0), "\n";  # 1
print "8 word class            = ", ("ab"   =~ m/\w/     ? 1 : 0), "\n";  # 1
print "9 anchor end            = ", ("abc"  =~ m/c$/     ? 1 : 0), "\n";  # 1
print "10 quantifier           = ", ("aaab" =~ m/a+b/    ? 1 : 0), "\n";  # 1
print "11 escaped delim        = ", ("a/b"  =~ m{a\/b}   ? 1 : 0), "\n";  # 1

# --- interpolation + escaped sigil in ONE pattern (the realistic combo) ---
my $name = "world";
my $tgt  = 'hello world @x';
print "12 combo interp+esc     = ", ($tgt =~ m/$name \@x/ ? 1 : 0), "\n";  # 1

# --- double-quoted strings: \$ and \@ are literal (D51), unaffected ---
my $dq = "cost \$5 and \@site";
print "13 dq dollar literal    = ", ($dq eq 'cost $5 and @site' ? 1 : 0), "\n";  # 1
print "14 dq value             = ", ($dq =~ m/\$/ ? 1 : 0), "\n";                 # 1 (a literal $ is present)

# --- D315 regression: $-anchor inside a group after an interpolated var ---
my $arg = "foo";
my $path = "foo/";
print "15 d315 anchor-in-group = ", ($path =~ m{^$arg(?:/|$)} ? 1 : 0), "\n";   # 1
print "done\n";