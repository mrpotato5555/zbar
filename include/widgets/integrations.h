#ifndef ZBAR_WIDGETS_INTEGRATIONS_H
#define ZBAR_WIDGETS_INTEGRATIONS_H

#include "bar.h"
#include "config.h"
#include "render.h"

/**
 * @brief Initialize integration system with scripts
 * @param scripts Script configuration from config file
 * @return 0 on success, -1 on failure
 */
int integrations_init(ZbarScripts *scripts);

/**
 * @brief Cleanup integration system
 */
void integrations_cleanup(void);

/**
 * @brief Update integration output (runs the plugin in the background)
 */
void integrations_update(void);

/**
 * @brief Read end of the running plugin process, or -1 (for poll())
 */
int integrations_poll_fd(void);

/**
 * @brief Drain process output/completion; call once per event loop pass
 */
void integrations_poll(void);

/**
 * @brief Invalidate script cache (force re-execution on next update)
 */
void integrations_invalidate_cache(void);

/**
 * @brief Draw integration widget in bar
 */
void integrations_draw(ZbarRender *r, int x, int y, int width, int height);

/**
 * @brief Handle left-click on integration widget
 * Switches to next script if multiple scripts configured
 * @return 1 if handled, 0 otherwise
 */
int integrations_click(int x, int width);

/**
 * @brief Handle right-click on integration widget
 * Calls current script with --click flag for custom actions
 * @return 1 if handled, 0 otherwise
 */
int integrations_right_click(void);

/**
 * @brief Get current integration output text
 * @return Pointer to output text buffer
 */
const char *integrations_get_text(void);

#endif
