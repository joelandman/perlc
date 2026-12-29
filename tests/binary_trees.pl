#!/usr/bin/env -S perl
# The Computer Language Benchmarks Game
# https://salsa.debian.org/benchmarksgame-team/benchmarksgame/
#
# contributed by Emanuele Zeppieri
# *reset* by A. Sinan Unur
# thread and depth tweaks by Richard Leach
#
# perlc note — SAFE (locked) variant of this benchmark.
#
# The original Computer Language Benchmarks Game version accumulates with
#   $checks[$depth] += $check
# and grabs work with
#   ( shift @tasks, shift @tasks )
# Both are NON-ATOMIC on `: shared` data — in real perl's threads::shared too,
# not just perlc (perl locks individual reads/writes, never a read-modify-write;
# its own docs say to wrap one in an explicit `lock`). A tight-loop micro-test
# (`$acc[0] += 1` from 8 threads) loses ~2/3 of the updates in perl and ~half in
# perlc. So the original's check values are racy: it prints stable numbers only
# by scheduling luck (coarse tasks make the `+=` rare, and perl's scheduler
# happens to dodge the race), and it flakes under a parallel worker pool.
#
# This variant wraps the work-pair grab in `lock(@tasks)` and the accumulation in
# `lock(@checks)`, making both atomic and the output deterministic. Verified
# byte-identical between real perl and perlc, standalone and under heavy CPU
# load. The two locks are taken in disjoint scopes (never held at once), so no
# lock-ordering deadlock is possible.
#
# The racy original is preserved in git history. Full analysis, the micro-test,
# and when the unsafe (non-atomic) semantics are the intended behaviour:
#   docs/shared_rmw_atomicity_design.md

use threads;
my @threads;

use threads::shared;
my @tasks  : shared;
my @checks : shared;
my $phase  : shared;

run(@ARGV);

sub bottomup_tree {
    my $depth = $_[0];
    ( --$depth )
      ? [ bottomup_tree($depth), bottomup_tree($depth) ]
      : [];
}

sub check_tree {
    1 + ( ( $_[0]->@* ) ? check_tree( $_[0][0] ) + check_tree( $_[0][1] ) : 2 );
}

sub stretch_tree {
    my ($stretch_depth) = @_;
    print "stretch tree of depth $stretch_depth\t check: ",
      check_tree( bottomup_tree($stretch_depth) ), "\n";
}

sub num_cpus {
    open my $fh, '</proc/cpuinfo' or return 4;
    my $cpus;
    while (<$fh>) {
        $cpus++ if /^processor\s+:/;
    }
    return $cpus;
}

sub depth_iteration {
    until ($phase) { sleep 1; }
    while ( 1 ) {
        my ( $depth, $iterations, $got );
        {
            lock(@tasks);                 # grab the (depth,iterations) pair atomically
            $got = 1 if @tasks;
            if ($got) {
                $depth      = shift @tasks;
                $iterations = shift @tasks;
            }
        }
        last unless $got;
        my $check = 0;
        foreach ( 1 .. $iterations ) {
            $check += check_tree( bottomup_tree($depth) );
        }
        {
            lock(@checks);                # accumulate atomically
            $checks[$depth] += $check;
        }
    }
}

sub run {
    my ( $max_depth, $min_depth ) = ( shift, 4 );
    $max_depth = $min_depth + 2 if $min_depth + 2 > $max_depth;

    my %depths;
    my $cpu_count = num_cpus();

    $phase = 0;

    stretch_tree( $max_depth + 1 );

    for ( 1 .. $cpu_count - 1 ) {
        push @threads, threads->create( \&depth_iteration );
    }

    my $longlived_tree = bottomup_tree($max_depth);

    for ( my $depth = $min_depth ; $depth <= $max_depth ; $depth += 2 ) {
        my $iterations = 2**( $max_depth - $depth + $min_depth );

        my $per_thread_iterations = int( $iterations / $cpu_count ) || 1;
        my $iterations_allocated  = 0;

        while ( $iterations_allocated < $iterations ) {
            push @tasks, ( $depth, $per_thread_iterations );
            $iterations_allocated += $per_thread_iterations;
        }

        $depths{$depth}{iterations} = $iterations;
    }

    $phase = 1;
    depth_iteration();

    for (@threads) {
        $_->join;
    }

    for my $depth ( sort { $a <=> $b } keys %depths ) {
        print $depths{$depth}{iterations},
          "\t trees of depth $depth\t check: ", $checks[$depth], "\n";
    }

    print "long lived tree of depth $max_depth\t check: ",
      check_tree($longlived_tree), "\n";
}

#notes, command-line, and program output
#NOTES:
#64-bit Ubuntu quad core
#This is perl 5, version 40
#subversion 0 (v5.40.0)
#x86_64-linux-thread-multi

# Wed, 15 Jan 2025 20:16:03 GMT

#COMMAND LINE:
# /opt/src/perl-5.40.0/bin/perl binarytrees.perl-6.perl 21

#PROGRAM OUTPUT:
#stretch tree of depth 22	 check: 8388607
#2097152	 trees of depth 4	 check: 65011712
#524288	 trees of depth 6	 check: 66584576
#131072	 trees of depth 8	 check: 66977792
#32768	 trees of depth 10	 check: 67076096
#8192	 trees of depth 12	 check: 67100672
#2048	 trees of depth 14	 check: 67106816
#512	 trees of depth 16	 check: 67108352
#128	 trees of depth 18	 check: 67108736
#32	 trees of depth 20	 check: 67108832
#long lived tree of depth 21	 check: 4194303

