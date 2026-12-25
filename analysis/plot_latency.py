import csv
import sys


def percentile(sorted_vals, p):
    if not sorted_vals:
        return 0
    k = min(len(sorted_vals) - 1, int(round(p / 100 * (len(sorted_vals) - 1))))
    return sorted_vals[k]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "latency.csv"
    net, total = [], []
    with open(path) as f:
        for row in csv.DictReader(f):
            net.append(int(row["net_ns"]))
            total.append(int(row["total_ns"]))
    if not net:
        print("no samples in", path)
        return

    net.sort()
    total.sort()
    print(f"samples: {len(net)}")
    print(f"{'':10}{'p50':>10}{'p99':>10}{'p99.9':>10}{'max':>10}   (microseconds)")
    for name, vals in (("network", net), ("total", total)):
        print(f"{name:10}"
              f"{percentile(vals, 50) / 1000:10.1f}"
              f"{percentile(vals, 99) / 1000:10.1f}"
              f"{percentile(vals, 99.9) / 1000:10.1f}"
              f"{vals[-1] / 1000:10.1f}")

    try:
        import matplotlib
        matplotlib.use("Agg")
        import matplotlib.pyplot as plt
    except ImportError:
        print("matplotlib not installed: skipping plot (pip3 install matplotlib)")
        return

    cap = percentile(total, 99.9) / 1000 or 1
    plt.figure(figsize=(8, 4))
    plt.hist([v / 1000 for v in total if v / 1000 <= cap], bins=100)
    plt.yscale("log")
    plt.xlabel("latency (microseconds)")
    plt.ylabel("packets (log scale)")
    plt.title("Feed handler latency: send -> book updated")
    plt.tight_layout()
    plt.savefig("latency_hist.png", dpi=150)
    print("saved latency_hist.png")


if __name__ == "__main__":
    main()