#include "rule_purpose.h"

#include "directory.h"
#include "path.h"
#include "written.h"

#include <stdlib.h>

void rule_purpose_check(const check_context *context) {
    const char *readme = context->kind == TREE_REPO ? "docs/README.md" : "README.md";
    char *on_disk = path_on_disk(context->repo_root, readme);
    char *content;
    size_t length;
    char *purpose;
    int unreadable = directory_read_file(on_disk, &content, &length) != 0;
    free(on_disk);
    if (unreadable) {
        return;
    }
    purpose = tarn_written_purpose(content, length);
    if (purpose == NULL) {
        report_add(context->out, SEVERITY_WARNED, readme, 1, "purpose-missing",
                   "the opening paragraph has no purpose sentence, which org-repos blocks and tarn map show for "
                   "this tree");
    }
    free(purpose);
    free(content);
}
