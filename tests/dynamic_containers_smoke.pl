$dd[2] = "e2";
print "arr=", $dd[2], " whole=[@dd]\n";
$hh{"k"} = "v";
print "hh=", $hh{"k"}, "\n";
$mm{"a","b"} = "mk";
print "mk=", $mm{"a","b"}, " ", $mm{"a\034b"}, "\n";
print "done\n";
