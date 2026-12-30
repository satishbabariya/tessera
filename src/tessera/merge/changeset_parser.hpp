
#ifndef TESSERA_SYNC_CHANGESET_PARSER_HPP
#define TESSERA_SYNC_CHANGESET_PARSER_HPP

#include <tessera/mixed.hpp>
#include <tessera/merge/changeset.hpp>
#include <tessera/util/input_stream.hpp>

namespace tessera::sync {
void parse_changeset(util::InputStream&, Changeset& out_log);
} // namespace tessera::sync

#endif // TESSERA_SYNC_CHANGESET_PARSER_HPP
