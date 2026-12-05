# D299h: format / write, deeper: numeric overflow and rounding, @0 zero
# fill, ^### blank on undef, ~ line suppression, @* and ^* multi-line
# fields, "..." truncation, $: line breaking, pages with $= / $- / $^L,
# switching $~ / $^ (and local $~), a lexical filehandle with select,
# write(FH), a braced argument list, a comment line, a format in a
# package, an undefined format, and formline into $^A.
use strict;
use warnings;
no warnings 'uninitialized';
our ($v, $x, $y, $n1, $n2, $txt, $item, $cost, $k, $kv);

format NUMS =
[@###.##] [@0##.#] [@####] [@.##] [@##]
$v,       $v,      $v,     $v,    $v
.
$~ = "NUMS";
for $v (0, -1, 3.14159, -2.5, 123456, 0.005, 1e10, "abc", "12abc", 99.995, -0.4, 1) { write; }

format CARET =
[^###.#] [^###.#] [^###] [@###]
$n1,     $n2,     $n1,   $n2
.
($n1, $n2) = (3.7, undef);
$~ = "CARET"; write;

our ($a1, $a2, $a3) = ("Line one", "", "Line three");
format TILDE =
# a comment line
Name: @<<<<<<<<<<<
      $a1
~     @<<<<<<<<<<<
      $a2
~     @<<<<<<<<<<<
      $a3
@<<< @<<< @<<<
{
  $a1,
  $a3, $a1
}
.
$~ = "TILDE"; write;

our $block = "first\nsecond\nthird";
format STAR =
Start: @* end
       $block
Each: ^*
      $block
~~    ^*
      $block
.
$~ = "STAR"; write;

format MORE =
[^<<<<<<<<<<<<<<<<<<<...] [@<<<<<<<<<...]
$txt,                      $kv
.
$~ = "MORE";
for (["short", "short"], ["exactly twenty chars plus more", "a much longer value"],
     ["onelongwordthatexceedsthefield more", "x"]) {
    ($txt, $kv) = @$_;
    write;
}

our $hy = "super-cali-fragilistic word-breaking test of hyphen-ated text";
format HYPH =
^<<<<<<<<<<<<~~
$hy
.
$~ = "HYPH"; write;
{
    local $: = " ";
    $hy = "super-cali-fragilistic-expi word-breaking";
    write;
}

format PAGE_TOP =
Item        Cost   p.@<
                     $%
.
format PAGE =
@<<<<<<<<< @##.##
$item,     $cost
.
$= = 5;
$^L = "--page break--\n";
$~ = "PAGE"; $^ = "PAGE_TOP";
for (1 .. 7) { ($item, $cost) = ("item$_", $_ * 1.5); write; }
print "page=$% left=$- len=$=\n";
$- = 0;
($item, $cost) = ("forced", 9.99);
write;
{ local $~ = "NUMS"; $v = 7; write; }
print "name=$~ page=$%\n";

format KV =
@<<<<< => @>>>>>
$k,       $kv
.
format KV_TOP =
-- key/value --
.
my $file = "/tmp/perlc_fmt_deep_$$.txt";
open(my $fh, '>', $file) or die;
my $old = select($fh); $~ = "KV"; $^ = "KV_TOP"; select($old);
for (["alpha", 1], ["beta", 22]) { ($k, $kv) = @$_; write($fh); }
close $fh;
open(OUT, '>>', $file) or die;
format OUT =
out: @<<<
     $k
.
$k = "bare"; write OUT;
close OUT;
open(my $in, '<', $file) or die; print while <$in>; close $in; unlink $file;

package Report;
our $title = "Quarterly";
format REPORT =
Title: @<<<<<<<<<<<
       $title
.
sub run { local $~ = "REPORT"; write; }
package main;
Report::run();

$~ = "NOPE";
eval { write; };
print "error: $@";

$^A = "";
my @list = ("a", "bb", "ccc");
formline("@<< @<< @<<\n", @list);
formline("[@>>>>]\n", 42);
print $^A, "len=", length($^A), "\n";
