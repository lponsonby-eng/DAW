# Live DAW

A DAW for performing classic dance/pop songs live, with Claude built in as a command-driven assistant. Reliability beats features.

- **Spec and hard rules:** [CLAUDE.md](CLAUDE.md)
- **Plan and progress:** [docs/migration-plan.md](docs/migration-plan.md)

| Folder | What's there |
| --- | --- |
| `src/` | The native app: C++20 + JUCE (coming in phase 0) |
| `analysis/` | Python 3.11 sidecar for offline analysis and Claude calls |
| `docs/tests/` | Manual test scripts, one per feature |
| `songs/` | One JSON file per song |
| `library/` | Plugin and preset index |
| `prototype/web/` | The first browser prototype, kept for reference |
