# Agent skills

Skills in the [Agent Skills][agent-skills] format: a directory with a
`SKILL.md` (YAML front matter with `name` and `description`, then the
instructions) and the scripts it uses. They do not depend on this
repository or on a particular distribution, and are meant to be copied.

| Skill | Use |
|---|---|
| [`nvidia-bug-report`](nvidia-bug-report/SKILL.md) | Diagnosing an NVIDIA driver problem on Linux and preparing a report for NVIDIA, including `nvidia-bug-report.log.gz` (with a wrapper for systems where `gzip` is `pigz`) and a privacy review of the archive |

## Installing

Inside this repository nothing needs to be installed:
`.claude/skills/` (Claude Code) and `.agents/skills/` (agents that read
that directory) link to the skills here, and `AGENTS.md` points to them
for any other agent.

For use elsewhere, copy the skill directory (or link it) to the place
the agent reads skills from, for example:

```sh
cp -r skills/nvidia-bug-report ~/.claude/skills/    # Claude Code, all projects
cp -r skills/nvidia-bug-report ~/.agents/skills/    # agents that read ~/.agents/skills
```

or into the `.claude/skills/` or `.agents/skills/` directory of another
project. Where an agent supports uploading skills (such as claude.ai),
upload the directory as a zip file. An agent without skill support can
be told to read `SKILL.md` before it starts; the scripts are run with
`bash <skill dir>/scripts/<script>`.

Check the agent's documentation for its skill directories; they differ
between agents and versions.

[agent-skills]: https://agentskills.io/specification
