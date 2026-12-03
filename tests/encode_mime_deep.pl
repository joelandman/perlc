# D299: find_mime_encoding / mime_name for the natively supported
# encodings, vs perl.
use Encode;
for my $n ("UTF-8", "utf-8", "Utf-8", " UTF-8 ", "utf8", "UTF8", "ISO-8859-1", "iso-8859-1",
           "ISO_8859-1", "latin1", "latin-1", "US-ASCII", "us-ascii", "ascii", "ANSI_X3.4-1968",
           "UTF-16", "UTF-16LE", "utf-16be", "UTF-32", "UTF-32LE", "utf-32be", "bogus", "") {
    my $e = Encode::find_mime_encoding($n);
    printf "%-16s %s\n", "\"$n\"", $e ? $e->name : "undef";
}
for my $n (qw(ascii utf8 utf-8-strict iso-8859-1 UTF-16 UTF-16LE UTF-16BE UTF-32 UTF-32LE UTF-32BE)) {
    my $e = find_encoding($n);
    printf "%-14s %s\n", $n, $e->mime_name;
}
my $e = Encode::find_mime_encoding("UTF-8");
my $bytes = $e->encode("caf\x{e9}");
print length($bytes), " ", join(",", map { ord } split //, $bytes), "\n";
print $e->decode($bytes) eq "caf\x{e9}" ? "roundtrip ok\n" : "roundtrip bad\n";
# a decoded (character) string compares by character with a Latin-1 byte
# string, and encode upgrades Latin-1 characters (D299)
my $chars = decode_utf8("caf\xc3\xa9");
my $latin = "caf\x{e9}";
print join(" ", ($chars eq $latin ? "eq" : "ne"), ($chars ne $latin ? 1 : 0), ($chars cmp $latin),
           ($latin lt decode_utf8("cag") ? 1 : 0), (decode_utf8("\xc3\xa9") gt "e" ? 1 : 0)), "\n";
print join(" ", map { length } encode_utf8($latin), Encode::encode("UTF-8", $latin),
           Encode::encode("iso-8859-1", $latin), Encode::encode("UTF-16LE", $latin)), "\n";
my @sorted = sort ("caf\x{e9}", decode_utf8("caf\xc3\xa8"), "cafe");
print join(",", map { length } @sorted), "\n";
