import argparse

parser = argparse.ArgumentParser()
parser.add_argument('-b', '--bench', action='store_true',
                    help='To display the benchmark')
parser.add_argument('-t', '--test', action='store_true',
                    help='To execute with the test')
parser.add_argument('-v', '--verbose', action='store_true',
                    help='Increase output verbosity.')
args = parser.parse_args()


v_verbose = False
v_bench = False
v_test = False

print(args.bench, args.test)
if (args.bench):
    v_bench = True
if (args.test):
    v_test = True
if args.verbose:
    v_verbose = True
