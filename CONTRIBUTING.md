# Contributing

Thank you for helping. Bug reports, questions and pull requests are all welcome.

## Before you start

For anything larger than a small fix, [open an issue](https://github.com/usedataplot/dataplot-unreal/issues) first,
so nobody works on something that cannot be merged.

DataPlot is developed in a private repository, and each release is copied here as one commit. So a pull
request is not merged with the button: we bring your change over, credit you in the commit, and it
appears here with the next release. We tell you in the pull request when that happens.

## Work on it

The core has nothing of Unreal in it, so its tests need no engine, only a C++17 compiler. They run on macOS
and Linux.

```sh
sh Tests/run.sh
```

| Where |  |
|---|---|
| `Private/Core/Client` | Policy, consent and identity |
| `Private/Core/Sender` | Sending, and what to do when that fails |
| `Private/Core/Policy`, `Value` | What may be collected, and JSON |
| `Public/DataPlot.h`, `Private/DataPlot.cpp` | What people call, in C++ and Blueprints |
| `Private/DataPlotHost` | Everything that is Unreal: frames, requests, files and the device |

## What we look for

- **It never breaks the app that uses it.** Public methods do not throw, and nothing waits on the
  network.
- **It collects nothing by surprise.** Whatever is read from a device goes through the data policy
  first.
- **All SDKs behave the same.** The cases in [`Tests/protocol`](Tests/protocol) run against
  every SDK, in every language, and against the server.
- **No dependencies.**
- **Plain words.** Names and comments say what something is for. A comment explains why, not what.
- **A test** for every change in behavior.
