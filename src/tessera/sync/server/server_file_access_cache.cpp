#include <tessera/sync/server/server_file_access_cache.hpp>

using namespace tessera;
using namespace _impl;


void ServerFileAccessCache::proper_close_all()
{
    while (m_first_open_file)
        m_first_open_file->proper_close(); // Throws
}


void ServerFileAccessCache::access(Slot& slot)
{
    if (slot.is_open()) {
        m_logger.trace(util::LogCategory::server, "Using already open database file: %1",
                       slot.database_path); // Throws

        // Move to front
        TESSERA_ASSERT(m_first_open_file);
        if (&slot != m_first_open_file) {
            remove(slot);
            insert(slot); // At front
            m_first_open_file = &slot;
        }
        return;
    }

    // Close least recently accessed database file
    if (m_num_open_files == m_max_open_files) {
        TESSERA_ASSERT(m_first_open_file);
        Slot& least_recently_accessed = *m_first_open_file->m_prev_open_file;
        least_recently_accessed.proper_close(); // Throws
    }

    slot.open(); // Throws
}

void ServerFileAccessCache::Slot::proper_close()
{
    if (is_open()) {
        m_cache.m_logger.detail("Closing database file: %1", database_path); // Throws
        do_close();
    }
}


void ServerFileAccessCache::Slot::open()
{
    TESSERA_ASSERT(!is_open());

    m_cache.m_logger.detail("Opening database file: %1", database_path); // Throws

    m_file.reset(new File{*this}); // Throws
    try {
        shrink(); // Throws
    }
    catch (...) {
        // It counts as open if there is a file, but is not in the list yet
        m_file.reset();
        throw;
    }

    m_cache.insert(*this);
    m_cache.m_first_open_file = this;
    ++m_cache.m_num_open_files;
}


// Space that is freed inside a file is used again, but not given back to the file
// system. This can be done only while nothing else has the file open, which for a
// file on a running server is when it is opened for the first time, or again
// after having been closed because too many others were open.
void ServerFileAccessCache::Slot::shrink()
{
    std::size_t file_size = std::size_t(util::File::get_size_static(database_path)); // Throws
    if (file_size < 0x100000)
        return;
    std::size_t used_size = m_file->shared_group->start_read()->get_used_space(); // Throws
    if (used_size >= file_size / 2)
        return;

    try {
        if (!m_file->shared_group->compact()) // Throws
            return;                           // Also open somewhere else
    }
    catch (const std::exception& e) {
        // Such as when the disk does not have room for the copy, or, on Windows,
        // when another program is reading the file. The original is still there,
        // but may not be open any more.
        m_cache.m_logger.warn("Could not shrink database file: %1: %2", database_path, e.what()); // Throws
        m_file.reset();
        m_file.reset(new File{*this}); // Throws
        return;
    }
    m_cache.m_logger.info("Shrunk database file from %1 to %2 bytes: %3", file_size,
                          util::File::get_size_static(database_path), database_path); // Throws
}
