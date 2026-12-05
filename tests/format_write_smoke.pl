# D299h: format / write: text and numeric fields, a page header with $%,
# ^<<< continuation with ~~, and formline/$^A.
use strict;
use warnings;
our ($id, $name, $food, $amount, $entry);
format STDOUT_TOP =
Household Pet Inventory, Page @#
                              $%
 ID   NAME          DIET            OUNCES
--------------------------------------------
.
format STDOUT =
@##   @<<<<<<<<<    @<<<<<<<<<<<    @#.##
$id,  $name,        $food,          $amount
.
for my $r ([12, "Buster", "Tuna", 1.0], [7, "Mittens", "Chicken liver pate", 2.25],
           [130, "Rex", "Kibble", 10.5]) {
    ($id, $name, $food, $amount) = @$r;
    write;
}
format WRAP =
Note: ^<<<<<<<<<<<<<<<<<<<<
      $entry
~~    ^<<<<<<<<<<<<<<<<<<<<
      $entry
.
$~ = "WRAP";
$entry = "The quick brown fox jumps over the lazy dog and keeps running far away.";
write;
print "left: [$entry]\n";
$^A = "";
formline("@<<<  @|||  @>>>\n", "l", "c", "r");
print $^A;
