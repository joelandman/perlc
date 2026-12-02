#!/usr/bin/env perl
# A named sub defined by a string eval inside a sub closes over that sub's
# lexicals (as perl does) and can be called by bareword afterwards.
use strict;
use warnings;

sub defsub { my @keep = (1, 2, 3); eval 'sub show_keep { scalar @keep }'; }
defsub();
print "show_keep=", show_keep(), "\n";
sub counter_gen { my $c = 0; eval 'sub next_id { ++$c }'; }
counter_gen();
print "ids=", next_id(), next_id(), next_id(), "\n";
