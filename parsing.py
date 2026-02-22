from argparse import ArgumentParser


def parse_flags() -> dict[str, bool]:
    """Parse args and return flags, bench, verbose, test and show with
    her state into a dict

    Returns:
        Dict[str, bool]: all flags and her state if is activate or no
    """

    # Set flag
    parser = ArgumentParser(
        description="Real-time face detection application with display."
        )

    parser.add_argument(
        '-b',
        '--bench',
        action='store_true',
        help='to display the benchmark'
        )

    parser.add_argument(
        '-t', '--test',
        action='store_true',
        help='to execute with the test'
        )

    parser.add_argument(
        '-v', '--verbose',
        action='store_true',
        help='increase output verbosity.'
        )

    parser.add_argument(
        '-s', '--show',
        action='store_true',
        help='display face detection.'
        )

    # Catch flag
    args = parser.parse_args()

    # Return args covert into dict that contains flag and her state
    return (args.__dict__)


def main() -> dict[str, bool]:
    flags: dict[str, bool] = parse_flags()
    return flags


if __name__ == "__main__":
    main()
