# Hash keys with and without the UTF-8 flag (D299b): a flagged key whose
# characters fit in Latin-1 is the same key as its Latin-1 bytes, as in
# perl; a key with wider characters stays distinct from its raw bytes.
use Encode;
my $chars = decode_utf8("caf\xc3\xa9");
my $bytes = "caf\x{e9}";
my %h = ($chars => 1);
print exists $h{$bytes} ? "same key\n" : "different keys\n";
$h{$bytes} = 2;
print scalar(keys %h), " $h{$chars}\n";
my $wide = decode_utf8("\xe2\x98\xba");
my %w = ($wide => "smile");
print exists $w{"\xe2\x98\xba"} ? "raw bytes hit\n" : "raw bytes miss\n";
my ($k) = keys %w;
print length($k), " $w{$k}\n";
