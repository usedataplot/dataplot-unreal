<p align="center">
  <a href="https://github.com/usedataplot/dataplot-unreal">
    <picture>
      <source media="(prefers-color-scheme: dark)" srcset="https://raw.githubusercontent.com/usedataplot/dataplot-unreal/main/.github/assets/logo-on-dark.png">
      <img alt="DataPlot" src="https://raw.githubusercontent.com/usedataplot/dataplot-unreal/main/.github/assets/logo-on-light.png" width="260">
    </picture>
  </a>
</p>

<h1 align="center">DataPlot for Unreal Engine</h1>

<p align="center">Know what people do in your game, with privacy rules built in.<br>For C++ and Blueprints.</p>

<p align="center">
  <a href="https://github.com/usedataplot/dataplot-unreal/actions/workflows/ci.yml"><img alt="Tests" src="https://img.shields.io/github/actions/workflow/status/usedataplot/dataplot-unreal/ci.yml?branch=main&style=flat-square&label=tests&labelColor=1f2937"></a>
  <a href="https://github.com/usedataplot/dataplot-unreal"><img alt="No dependencies" src="https://img.shields.io/badge/dependencies-0-5e6ad2?style=flat-square&labelColor=1f2937"></a>
  <a href="https://github.com/usedataplot/dataplot-unreal/blob/main/LICENSE"><img alt="MIT license" src="https://img.shields.io/badge/license-MIT-5e6ad2?style=flat-square&labelColor=1f2937"></a>
</p>

> **Early days.** DataPlot is in development and not open to everybody yet. Until 1.0, a new minor version
> may change the API. The [changelog](https://github.com/usedataplot/dataplot-unreal/blob/main/CHANGELOG.md) says what to do then.
>
> **Preview.** The core is tested with every change. The part that talks to the engine has not been compiled with
> it yet, so expect to fix something small, and please tell us what.

- **Privacy first.** It asks your project what it may collect, and asks people first where that is needed.
- **Works offline.** Events wait on the device, and are sent when there is a connection.
- **Out of the way.** Nothing waits on the network. A frame costs next to nothing.
- **No dependencies.** Only modules that come with the engine.

## Install

In the folder of your project:

```sh
git clone --branch v0.1.0 https://github.com/usedataplot/dataplot-unreal Plugins/DataPlot
```

Inside a repository, use `git submodule add` instead of `git clone`. Then open the project, and let it build
the plugin. That needs a C++ project: a Blueprint one becomes it with **Tools → New C++ Class**. It is made
for Unreal Engine 5.

To use it from C++, add `"DataPlot"` to `PublicDependencyModuleNames` in your `Build.cs`.

## Quick start

The key and the host are on the setup page of your project.

```cpp
#include "DataPlot.h"

void UMyGameInstance::Init()
{
	Super::Init();
	UDataPlot::Initialize(TEXT("dp_…"), TEXT("https://…"));
}
```

Then, from anywhere:

```cpp
UDataPlot::Screen(TEXT("Level 3"));
UDataPlot::Track(TEXT("level_completed"), FDataPlotProperties().Set(TEXT("level"), 3).Set(TEXT("stars"), 2));
UDataPlot::Identify(TEXT("user_123"), FDataPlotProperties().Set(TEXT("plan"), TEXT("pro")));
```

In Blueprints, the same nodes are under **DataPlot**: **Initialize DataPlot**, **Track Event**, and **Set Text
Property** and the like to fill a variable of the type **DataPlot Properties**.

## Events with a name

```cpp
UDataPlot::TrackNamed(
	TEXT("Level completed"),              // what your team reads
	TEXT("level_completed"),              // what reports use: never change it
	TEXT("Reached the exit"),
	FDataPlotProperties().Set(TEXT("level"), 3));
```

Leave the ID empty and it is made from the name.

## What it collects

Each project has a data policy, chosen in DataPlot under **Data and privacy**. The SDK asks for it when it
starts. Code can make it stricter, never looser:

```cpp
FDataPlotOptions Options;
Options.ApiKey = TEXT("dp_…");
Options.Host = TEXT("https://…");
Options.Policy = EDataPlotPolicy::Eu;
Options.Blocked = {TEXT("email")};
UDataPlot::InitializeWithOptions(Options);
```

Until it knows the policy, the SDK reads nothing about the device, stores nothing and sends nothing. What you
track in the meantime waits in memory. It never uses a device or advertising ID. The version in your
project settings is always sent.

### Asking for consent

Where the policy asks people first (visitors from Europe, unless you turn that off), nothing is stored or
sent until they agree:

```cpp
UDataPlot::OnConsentNeeded([this] { ShowBanner(); });

// From the buttons in your banner
UDataPlot::GrantConsent(); // also sends what waited
UDataPlot::DenyConsent();  // stops, and forgets who they are
```

The answer is remembered. `UDataPlot::GetConsent()` says `Granted`, `Denied`, `Needed`, `NotNeeded` or `Unknown`.

A policy helps you follow the law. It does not do it for you: what you must ask and tell people depends on
where they are and what you use the data for.

## Methods

Every function returns at once and may be called from any thread, except the two that answer something.

| Function | Does |
|---|---|
| `Screen(Name, Properties)` | Sends `screen_viewed` |
| `Track(Event, Properties)`, `TrackNamed(…)` | Records an event. Properties are copied when you call it |
| `Identify(UserId, Traits)` | Sends `$identify`; later events carry `user_id` |
| `Group(GroupId, Traits)` | Sends `$group`; later events carry `context.group_id` |
| `Reset()` | Forgets the user and group and starts a new anonymous ID. Call it on sign-out |
| `GrantConsent()`, `DenyConsent()`, `GetConsent()` | The person's answer, and whether to ask |
| `OptOut()`, `OptIn()`, `HasOptedOut()` | Stops and restarts collection on this device. Remembered |
| `Flush(Done)` | Sends everything waiting now, then calls back |
| `Shutdown(Done)` | Sends what is left and stops |

## Options

| Option | Default |  |
|---|---|---|
| `ApiKey`, `Host` | required | A project's write key, and the address events are sent to |
| `Policy` | `Project` | `Eu` or `Balanced` only make it stricter |
| `bRequireConsent` | `false` | Ask first here, also if the project does not |
| `Blocked` | none | Properties with these names are removed, at any depth |
| `bRemotePolicy` | `true` | Ask DataPlot for the project's policy. When off, only these options decide here |
| `Context` |  | Sent with every event |
| `FlushAt` | `20` | Send once this many events are waiting (at most 500) |
| `FlushInterval` | `5` seconds | Send waiting events after this long |
| `MaxQueueSize` | `1000` | Most events kept while offline; the oldest are dropped first |
| `Timeout` | `10` seconds | Give up on a request after this long and retry it |
| `bDebug` | `false` | Log what the SDK does, as `LogDataPlot` |

## How it sends

- Sends batches of up to 500 events to `POST {host}/v1/events`.
- Retries `5xx`, `408`, `429` (after `Retry-After`) and network errors with exponential backoff and jitter,
  keeping each event's `event_id` so the server can deduplicate. `413` splits the batch, `401` stops
  sending until `InitializeWithOptions` gives a new key, `402` drops the batch and pauses for five minutes, and
  other `4xx` drop it.
- Sends in the background while the game runs, and keeps what could not be sent in `Saved/DataPlot`.

## Other platforms

There are SDKs for [browsers](https://github.com/usedataplot/dataplot-web),
[Node.js](https://github.com/usedataplot/dataplot-server),
[Python](https://github.com/usedataplot/dataplot-python),
[Go](https://github.com/usedataplot/dataplot-go), [PHP](https://github.com/usedataplot/dataplot-php),
[Ruby](https://github.com/usedataplot/dataplot-ruby),
[Java](https://github.com/usedataplot/dataplot-java),
[.NET](https://github.com/usedataplot/dataplot-dotnet), [React
Native](https://github.com/usedataplot/dataplot-react-native),
[Swift](https://github.com/usedataplot/dataplot-swift),
[Kotlin](https://github.com/usedataplot/dataplot-kotlin),
[Flutter](https://github.com/usedataplot/dataplot-flutter) and
[Unity](https://github.com/usedataplot/dataplot-unity) too.

## Help and contributing

Found a bug, or missing something? [Open an issue](https://github.com/usedataplot/dataplot-unreal/issues).
Pull requests are welcome: [how to contribute](https://github.com/usedataplot/dataplot-unreal/blob/main/CONTRIBUTING.md).
What changed in each version is in the [changelog](https://github.com/usedataplot/dataplot-unreal/blob/main/CHANGELOG.md).

## License

[MIT](https://github.com/usedataplot/dataplot-unreal/blob/main/LICENSE)
