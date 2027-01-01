#ifndef REVISION_UTILS_HPP__
#define REVISION_UTILS_HPP__

#include <QString>

QString revision (QString const& svn_rev_string = QString {});
QString display_revision ();
QString version (bool include_patch = true);
QString base_version (bool include_patch = true); // the WSJT-X release we are based on
QString program_title (QString const& revision = QString {});
QString http_user_agent ();

#endif
