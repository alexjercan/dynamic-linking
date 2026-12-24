#ifndef OFFICE_SIM_H
#define OFFICE_SIM_H

#include "../agent/agent_manager.h"
#include "office_map.h"

#define OFFICE_ERRAND_LIMIT 4
/* The start of a popup with a message to another agent. */
#define OFFICE_TOAST_RECIPIENT "-> %s: "

/* Where a worker is or wants to be. The agent never chooses this: it follows from what the agent does. */
typedef enum {
    OFFICE_AT_DESK,        // Works, has a question for the user, or stopped working a short time ago.
    OFFICE_AT_LOUNGE,      // Idle or stopped. An agent that only thinks also has this goal, but stands still.
    OFFICE_AT_WHITEBOARD,  // Used a to-do tool.
    OFFICE_AT_SERVER_RACK, // Used a background job tool.
    OFFICE_AT_PRINTER,     // Presented a file.
    OFFICE_AT_AGENT,       // Sent a message to another agent.
    OFFICE_AT_COFFEE_TABLE, // Called to a meeting or to a coffee break.
    OFFICE_PLACE_COUNT,
} Office_Place;

/* A short visit. Errands run in order, before the worker goes to its desk or to the lounge. */
typedef struct {
    Office_Place place;
    uint32_t target;  // Agent ID for OFFICE_AT_AGENT.
    int spot;         // Claimed spot of the zone, or -1.
    float left;       // Seconds to stay after the arrival.
    bool check;       // At the server rack: look at a running job. Ends when the agent no longer waits for it.
    bool meeting;     // At the coffee table: also stay while the agent has a turn.
    float age;        // Seconds since this errand became the current one.
} Office_Errand;

/* What an agent said, in a popup above its employee. A new one replaces it. */
typedef struct {
    char text[AGENT_NAME_CAP + AGENT_EVENT_TEXT_CAP + sizeof OFFICE_TOAST_RECIPIENT];
    float left;  // Seconds to show. Zero means no popup.
    bool held;   // The time stops while the user points at it.
} Office_Toast;

typedef struct {
    Agent_Summary info;  // From the last sync. A zero ID means that the desk is free.
    Office_Tile tile;    // The tile that the worker stands on or walks to.
    Office_Direction facing;
    float offset;        // Pixels left to walk to tile. Zero means standing.
    Office_Place place;  // The current goal.
    bool arrived;        // Uses place.
    float think_seconds; // Length of the current turn.
    float desk_left;     // Seconds to stay at the desk when idle. Zero means that the worker does not belong there.
    Office_Errand errands[OFFICE_ERRAND_LIMIT];
    size_t errand_count;
    float check_pause;   // Seconds in the lounge until the next look at a running job.
    bool carrying_box;   // A new employee brings its things. It does nothing else until they are on the desk.
    float unpack_left;   // Seconds to unpack. Not zero only while the box stands on the desk.
    Office_Toast toast;
} Office_Worker;

/* A fired employee. Its agent is gone already. It packs its things and leaves through the door. */
typedef enum {
    OFFICE_LEAVER_NONE,
    OFFICE_LEAVER_TO_DESK,  // An employee that still carries its box skips the desk.
    OFFICE_LEAVER_PACKS,    // The box stands on the desk.
    OFFICE_LEAVER_TO_DOOR,  // Carries the box.
    OFFICE_LEAVER_EXITS,    // Walks through the door.
} Office_Leaver_Stage;

typedef struct {
    Office_Worker worker;  // Uses only info, tile, facing, and offset.
    Office_Leaver_Stage stage;
    float pack_left;       // Seconds to pack.
    float age;             // Seconds since the agent was fired.
} Office_Leaver;

/* Plain data. It moves to the next module generation as it is. */
typedef struct {
    Office_Worker workers[OFFICE_DESK_COUNT];  // Worker i has desk i + 1.
    Office_Leaver leavers[OFFICE_DESK_COUNT];  // In no order. They use no desk and block nobody.
    bool opened;  // Later agents are new employees. They bring a box through the door.
} Office_Sim;

/* Take the current agents. New ones get a worker and missing ones leave. */
void office_sim_sync(Office_Sim *sim, const Agent_Summary *agents, size_t count);
void office_sim_event(Office_Sim *sim, const Agent_Event *event);
/* Call the employees to the coffee table at once. A meeting is for everybody. A break is only for
 * the ones that are idle, and work ends it. */
void office_sim_gather(Office_Sim *sim, bool meeting);
/* Stop the time of the popup of one agent, or of none with a zero agent. */
void office_sim_hold_toast(Office_Sim *sim, uint32_t agent);
/* Remove the popup of an agent. */
void office_sim_drop_toast(Office_Sim *sim, uint32_t agent);
void office_sim_update(Office_Sim *sim, float seconds);

const Office_Worker *office_sim_worker(const Office_Sim *sim, uint32_t agent);
/* The front worker at a point in room pixels, or NULL. */
const Office_Worker *office_sim_at(const Office_Sim *sim, Vector2 room);
/* The image of a worker in room pixels. Use office_view_rectangle for the screen. */
Rectangle office_worker_area(const Office_Worker *worker);
bool office_worker_seated(const Office_Worker *worker);
bool office_worker_walking(const Office_Worker *worker);
/* Has a turn and stands where the turn found it. */
bool office_worker_thinking(const Office_Worker *worker);
bool office_worker_typing(const Office_Worker *worker);
/* From 0 to 1 on the way in through the door. */
float office_worker_alpha(const Office_Worker *worker);
/* Idle while its background job runs. */
bool office_worker_waits_for_job(const Office_Worker *worker);
/* Zero without a popup. Goes from 1 to 0 in its last moment. */
float office_worker_toast_alpha(const Office_Worker *worker);
/* From 1 to 0 on the way out through the door. */
float office_leaver_alpha(const Office_Leaver *leaver);

#endif
