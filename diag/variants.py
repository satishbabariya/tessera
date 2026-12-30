import re, sys
s = open('diag/old.cpp', newline='').read().replace('\r', '')
v = sys.argv[1]
def sub(a, b, n=1):
    global s
    assert s.count(a) >= 1, a
    i = s.index('void ChangesetIndex::add_changeset'); j = s.index('size_t get_object_ids_in_instruction', i)
    f = s[i:j]; assert a in f, a
    s = s[:i] + f.replace(a, b) + s[j:]
ET = '''        else if (instr.get_if<Instruction::EraseTable>()) {
            TESSERA_TERMINATE("Call scan_changeset() before add_changeset().");
        }
'''
EC = ET.replace('EraseTable', 'EraseColumn')
EV = '''    if (!log.empty())
        m_everything[&log] = std::vector<Changeset::Range>(1, Changeset::Range{log.begin(), log.end()});

'''
LOOP = '''            for (size_t i = 1; i < num_ids; ++i) {
                TESSERA_ASSERT(&cg == &object_conflict_group(ids[i]));
            }
'''
if 'T' in v: sub(ET, ''); sub(EC, '')
if 'E' in v: sub(EV, '')
if 'L' in v: sub(LOOP, '')
if 'N' in v: s = s.replace('void ChangesetIndex::add_instruction_at', '__declspec(noinline) void ChangesetIndex::add_instruction_at')
if 'G' in v: s = s.replace('size_t get_object_ids_in_instruction', '__declspec(noinline) size_t get_object_ids_in_instruction')
if 'O' in v: s = s.replace('auto ChangesetIndex::object_conflict_group', '__declspec(noinline) auto ChangesetIndex::object_conflict_group')
if 'V' in v: sub('    for (auto it = log.begin(); it != log.end(); ++it) {', '    const auto log_end = log.end();\n    for (auto it = log.begin(); it != log_end; ++it) {')
if 'P' in v:
    s = '#include <cstdio>\n' + s
    sub('            add_instruction_at(cg.ranges, log, it);\n        }\n    }\n}', '''            add_instruction_at(cg.ranges, log, it);
            if (shown < 12) std::fprintf(stderr, "TRACE at %d of %d ids %d: ranges %d, first %d..%d groups %d\\n", int(it.m_inner - log.begin().m_inner), int(log.size()), int(num_ids), int(cg.ranges[&log].size()), int(cg.ranges[&log][0].begin.m_inner - log.begin().m_inner), int(cg.ranges[&log][0].end.m_inner - log.begin().m_inner), int(m_num_conflict_groups));
        }
    }
    ++shown;
}''')
    sub('void ChangesetIndex::add_changeset', 'static int shown = 0;\nvoid ChangesetIndex::add_changeset')
open('src/tessera/merge/changeset_index.cpp', 'w').write(s)
