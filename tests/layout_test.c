#include "config.h"
#include "layout.h"
#include "path.h"
#include "test_assert.h"

#include <stdlib.h>

/** The fixture roots live beside each other; arguments[2] names the folder holding them all. */
static char *fixture_root(const char *roots, const char *name) {
    return path_join(roots, name);
}

static void expect_layout(const char *roots, const char *name, const char *const *expected) {
    char *root = fixture_root(roots, name);
    tarn_layout layout;
    string_list lines;
    size_t index;
    string_list_init(&lines);
    EXPECT_TRUE(tarn_layout_read(root, &layout) == 0);
    tarn_layout_describe(&layout, &lines);
    for (index = 0; expected[index] != NULL || index < lines.count; index++) {
        const char *actual_line = index < lines.count ? lines.items[index] : "(no line)";
        EXPECT_TEXT(actual_line, expected[index] != NULL ? expected[index] : "(no line)");
        if (expected[index] == NULL) {
            break;
        }
    }
    string_list_free(&lines);
    tarn_layout_free(&layout);
    free(root);
}

static void family_is_org(const char *roots) {
    static const char *const expected[] = {"org compose (family)", "  repo compose/a", "  repo compose/b",
                                           "org weivel (family)",  "  repo weivel/core", NULL};
    expect_layout(roots, "family-is-org", expected);
}

static void sub_org_by_docs_tree(const char *roots) {
    static const char *const expected[] = {"org spisor (family)",
                                           "  repo spisor/docs",
                                           "  sub-org spisor/forebay (docs-tree)",
                                           "    repo spisor/forebay/app",
                                           "    repo spisor/forebay/docs",
                                           "  group spisor/loose (group)",
                                           "    repo spisor/loose/docs",
                                           NULL};
    expect_layout(roots, "sub-org-by-docs-tree", expected);
}

static void sub_org_by_account_name(const char *roots) {
    static const char *const expected[] = {"org spisor (family)",
                                           "  sub-org spisor/Forebay (account-name)",
                                           "    repo spisor/Forebay/claude-code-proxy",
                                           "  group spisor/shared (group)",
                                           "    repo spisor/shared/library",
                                           NULL};
    expect_layout(roots, "sub-org-by-account-name", expected);
}

static void group(const char *roots) {
    static const char *const expected[] = {"org intisy (family)",
                                           "  repo intisy/docs",
                                           "  group intisy/tools (group)",
                                           "    group intisy/tools/deeper (group)",
                                           "      repo intisy/tools/deeper/workspace",
                                           "    repo intisy/tools/tarn",
                                           NULL};
    expect_layout(roots, "group", expected);
}

static void nested_checkout_skipped(const char *roots) {
    static const char *const expected[] = {"org spisor (family)", "  group spisor/shared (group)",
                                           "    repo spisor/shared/library", NULL};
    expect_layout(roots, "nested-checkout-skipped", expected);
}

static void dot_folder_skipped(const char *roots) {
    static const char *const expected[] = {"org intisy (family)", "  repo intisy/seen", NULL};
    expect_layout(roots, "dot-folder-skipped", expected);
}

static void junction_not_followed(const char *roots) {
    static const char *const expected[] = {"org intisy (family)", "  repo intisy/tarn", NULL};
    expect_layout(roots, "junction-not-followed", expected);
}

static void root_of_repos(const char *roots) {
    static const char *const expected[] = {"repo a", "repo b", NULL};
    expect_layout(roots, "root-of-repos", expected);
}

static void no_remote(const char *roots) {
    static const char *const expected[] = {"org compose (family)", "  repo compose/local [no remote]",
                                           "  repo compose/shared", NULL};
    expect_layout(roots, "no-remote", expected);
}

static void account_differs(const char *roots) {
    static const char *const expected[] = {"org slimefun (family)",
                                           "  repo slimefun/a",
                                           "  repo slimefun/b",
                                           "  repo slimefun/c",
                                           "  repo slimefun/d [account differs: Slimefun-Addon-Community]",
                                           NULL};
    expect_layout(roots, "account-differs", expected);
}

static void same_repo_twice(const char *roots) {
    static const char *const expected[] = {"org intisy (family)",
                                           "  repo intisy/fork [account differs: someone]",
                                           "  repo intisy/one [also at intisy/two]",
                                           "  repo intisy/unrelated",
                                           NULL};
    expect_layout(roots, "same-repo-twice", expected);
}

static void superproject_is_org(const char *roots) {
    static const char *const expected[] = {"org scad (family)",
                                           "  repo scad",
                                           "  group scad/models (group)",
                                           "    group scad/models/cases (group)",
                                           "      repo scad/models/cases/pi",
                                           "repo workspace",
                                           NULL};
    expect_layout(roots, "superproject-is-org", expected);
}

static void vendor_folder_vendored(const char *roots) {
    static const char *const expected[] = {"org intisy (family)",
                                           "  group intisy/tools (group)",
                                           "    repo intisy/tools/tarn",
                                           "    repo intisy/tools/workflows",
                                           "  group intisy/vendor (group)",
                                           "    repo intisy/vendor/OmniRoute [vendored]",
                                           NULL};
    expect_layout(roots, "vendor-folder-vendored", expected);
}

static void foreign_files_unread(const char *roots) {
    static const char *const expected[] = {"org intisy (family)", "  repo intisy/tarn", NULL};
    expect_layout(roots, "foreign-files-unread", expected);
}

static void root_remembered(const char *roots, const char *work_folder) {
    char *state = path_join(work_folder, "state");
    char *given = fixture_root(roots, "family-is-org");
    char *root = NULL;
    char *remembered = NULL;
    EXPECT_TRUE(tarn_root_resolve(given, work_folder, state, &root) == 0);
    EXPECT_TRUE(tarn_root_resolve(NULL, work_folder, state, &remembered) == 0);
    EXPECT_TEXT(remembered, root != NULL ? root : "");
    free(remembered);
    free(root);
    free(given);
    free(state);
}

static void root_found_walking_up(const char *roots, const char *work_folder) {
    char *state = path_join(work_folder, "state");
    roots = getenv("TARN_OUTSIDE_ROOTS");
    char *start = fixture_root(roots, "root-found-walking-up/intisy/tarn/src/deep");
    char *expected = fixture_root(roots, "root-found-walking-up");
    char *expected_absolute = tarn_absolute_path(work_folder, expected);
    char *root = NULL;
    EXPECT_TRUE(tarn_root_resolve(NULL, start, state, &root) == 0);
    EXPECT_TEXT(root, expected_absolute);
    free(root);
    free(expected_absolute);
    free(expected);
    free(start);
    free(state);
}

static const char *fixture_roots;

#define LAYOUT_CASE(function)                                                                                          \
    static void run_##function(const char *work_folder) {                                                              \
        (void)work_folder;                                                                                             \
        function(fixture_roots);                                                                                       \
    }
#define ROOT_CASE(function)                                                                                            \
    static void run_##function(const char *work_folder) {                                                              \
        function(fixture_roots, work_folder);                                                                          \
    }

LAYOUT_CASE(family_is_org)
LAYOUT_CASE(sub_org_by_docs_tree)
LAYOUT_CASE(sub_org_by_account_name)
LAYOUT_CASE(group)
LAYOUT_CASE(nested_checkout_skipped)
LAYOUT_CASE(dot_folder_skipped)
LAYOUT_CASE(junction_not_followed)
LAYOUT_CASE(root_of_repos)
LAYOUT_CASE(no_remote)
LAYOUT_CASE(account_differs)
LAYOUT_CASE(same_repo_twice)
LAYOUT_CASE(superproject_is_org)
LAYOUT_CASE(foreign_files_unread)
LAYOUT_CASE(vendor_folder_vendored)
ROOT_CASE(root_remembered)
ROOT_CASE(root_found_walking_up)

static const test_case cases[] = {
    {"family-is-org", run_family_is_org},
    {"sub-org-by-docs-tree", run_sub_org_by_docs_tree},
    {"sub-org-by-account-name", run_sub_org_by_account_name},
    {"group", run_group},
    {"nested-checkout-skipped", run_nested_checkout_skipped},
    {"dot-folder-skipped", run_dot_folder_skipped},
    {"junction-not-followed", run_junction_not_followed},
    {"root-of-repos", run_root_of_repos},
    {"no-remote", run_no_remote},
    {"account-differs", run_account_differs},
    {"same-repo-twice", run_same_repo_twice},
    {"superproject-is-org", run_superproject_is_org},
    {"foreign-files-unread", run_foreign_files_unread},
    {"vendor-folder-vendored", run_vendor_folder_vendored},
    {"root-remembered", run_root_remembered},
    {"root-found-walking-up", run_root_found_walking_up},
};

/** `layout_test describe <root>` prints the layout of any root, which is how a real tree is looked at by hand. */
static int describe(const char *root) {
    tarn_layout layout;
    string_list lines;
    size_t index;
    if (tarn_layout_read(root, &layout) != 0) {
        fprintf(stderr, "%s is not a folder\n", root);
        return 2;
    }
    string_list_init(&lines);
    tarn_layout_describe(&layout, &lines);
    for (index = 0; index < lines.count; index++) {
        printf("%s\n", lines.items[index]);
    }
    string_list_free(&lines);
    tarn_layout_free(&layout);
    return 0;
}

int main(int argument_count, char **arguments) {
    if (argument_count == 3 && strcmp(arguments[1], "describe") == 0) {
        return describe(arguments[2]);
    }
    fixture_roots = getenv("TARN_FIXTURE_ROOTS");
    if (fixture_roots == NULL) {
        fprintf(stderr, "TARN_FIXTURE_ROOTS names no folder\n");
        return 2;
    }
    return test_run_named(cases, sizeof cases / sizeof cases[0], argument_count, arguments);
}
