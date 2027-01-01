# D372 deep: `require File::Glob` (bare, string, and repeated forms) plus
# qualified calls/constants must all work without inlining the real
# XS-dependent File/Glob.pm; `use File::Glob` tag imports must be
# unaffected, and require+use may mix in one program.
# (1) bare require, then qualified bsd_glob + GLOB_CSH constant
require File::Glob;
print "r1=", (File::Glob::bsd_glob(__FILE__) eq __FILE__ ? "y" : "n"), "\n";
print "r1csh=", File::Glob::GLOB_CSH(), "\n";
# (2) require again — no-op, must not re-run or die
require File::Glob;
print "r2-ok\n";
# (3) string form of require
require "File/Glob.pm";
print "r3=", (File::Glob::bsd_glob(__FILE__) eq __FILE__ ? "y" : "n"), "\n";
# (4) use with a tag after the requires — imports still work
use File::Glob ':bsd_glob';
print "r4=", (bsd_glob(__FILE__) eq __FILE__ ? "y" : "n"), "\n";
# (5) bare use (real @EXPORT is empty — nothing imported, no error)
use File::Glob;
print "r5-ok\n";
# (6) a created file is found by a pattern glob, then cleaned up
open my $fh, ">", "d372_tmp.txt" or die $!;
print $fh "x\n";
close $fh;
my @m = bsd_glob("d372_*.txt");
print "r6=", (scalar(@m) == 1 && $m[0] eq "d372_tmp.txt" ? "y" : "n"), "\n";
unlink "d372_tmp.txt";